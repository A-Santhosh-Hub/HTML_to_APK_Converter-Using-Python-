package com.example.webapp.template;

import android.annotation.SuppressLint;
import android.app.AlertDialog;
import android.content.ActivityNotFoundException;
import android.content.ContentResolver;
import android.content.ContentValues;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.pm.ProviderInfo;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Process;
import android.provider.MediaStore;
import android.util.Base64;
import android.util.Log;
import android.view.View;
import android.view.ViewGroup;
import android.webkit.GeolocationPermissions;
import android.webkit.JsPromptResult;
import android.webkit.JsResult;
import android.webkit.MimeTypeMap;
import android.webkit.PermissionRequest;
import android.webkit.URLUtil;
import android.webkit.ValueCallback;
import android.webkit.WebChromeClient;
import android.webkit.WebResourceRequest;
import android.webkit.WebResourceResponse;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.Toast;

import androidx.appcompat.app.AppCompatActivity;
import androidx.webkit.WebViewCompat;
import androidx.webkit.WebViewFeature;

import org.json.JSONException;
import org.json.JSONObject;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.util.Collections;
import java.util.Locale;
import java.util.concurrent.ArrayBlockingQueue;
import java.util.concurrent.RejectedExecutionException;
import java.util.concurrent.ThreadPoolExecutor;
import java.util.concurrent.TimeUnit;

public class MainActivity extends AppCompatActivity {
    private static final String TAG = "APKBuilder";
    private static final String APP_ORIGIN = "https://appassets.androidplatform.net";
    private static final String ENTRY_PATH = "__APP_ENTRY_PATH__";
    private static final String APP_URL = APP_ORIGIN + ENTRY_PATH;
    private static final boolean SPA_FALLBACK = /* SPA_FALLBACK */ false;
    private static final boolean NETWORK_ENABLED = /* NETWORK_ENABLED */ true;
    private static final int SAVE_FILE = 1002;
    private static final int MAX_DOWNLOAD_BYTES = 16 * 1024 * 1024;
    private static final int MAX_BRIDGE_CHARS = MAX_DOWNLOAD_BYTES * 4 / 3 + 4096;

    private final ThreadPoolExecutor downloads = new ThreadPoolExecutor(
        1, 1, 0, TimeUnit.MILLISECONDS, new ArrayBlockingQueue<>(2)
    );
    private WebView webView;
    private WebPermissions permissions;
    private WebFileChooser fileChooser;
    private byte[] pendingSave;
    private AlertDialog previewDialog;
    private AlertDialog downloadDialog;
    private View customView;
    private WebChromeClient.CustomViewCallback customViewCallback;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        setContentView(R.layout.activity_main);
        webView = findViewById(R.id.webview);
        permissions = new WebPermissions(this);
        fileChooser = new WebFileChooser(this, permissions);

        WebSettings settings = webView.getSettings();
        configureWebView(settings);
        settings.setDomStorageEnabled(true);
        settings.setDatabaseEnabled(true);
        settings.setGeolocationEnabled(WebPermissions.LOCATION);
        settings.setMediaPlaybackRequiresUserGesture(false);
        settings.setLoadWithOverviewMode(true);
        settings.setUseWideViewPort(true);
        settings.setBuiltInZoomControls(true);
        settings.setDisplayZoomControls(false);

        boolean injectAfterLoad = installBridge();

        webView.setWebViewClient(new WebViewClient() {
            @Override
            public WebResourceResponse shouldInterceptRequest(WebView view, WebResourceRequest request) {
                Uri url = request.getUrl();
                if (isAppOrigin(url)) return serveLocalRequest(request);
                if (!NETWORK_ENABLED && ("https".equals(url.getScheme()) || "http".equals(url.getScheme()))) {
                    return statusResponse(403, "Network disabled");
                }
                return null;
            }

            @Override
            public boolean shouldOverrideUrlLoading(WebView view, WebResourceRequest request) {
                Uri url = request.getUrl();
                String scheme = url.getScheme();
                if (isAppOrigin(url) || "about".equals(scheme) ||
                        (NETWORK_ENABLED && "https".equals(scheme))) {
                    return false;
                }
                if (request.isForMainFrame() && request.hasGesture()) {
                    if ("blob".equals(scheme) && isAppPage(view.getUrl())) {
                        fetchLocalDownload(url.toString());
                    } else {
                        openExternalLink(url);
                    }
                }
                return true;
            }

            @Override
            public void onPageFinished(WebView view, String url) {
                if (injectAfterLoad && isAppPage(url) && isAppPage(view.getUrl())) {
                    try {
                        view.evaluateJavascript(readBridge(), null);
                    } catch (IOException e) {
                        Log.e(TAG, "Could not read the app bridge", e);
                    }
                }
            }
        });
        webView.setWebChromeClient(new WebChromeClient() {
            @Override
            public boolean onShowFileChooser(WebView view, ValueCallback<Uri[]> callback,
                                             FileChooserParams params) {
                return fileChooser.open(params, callback);
            }

            @Override
            public void onPermissionRequest(PermissionRequest request) {
                permissions.onMediaRequest(request);
            }

            @Override
            public void onPermissionRequestCanceled(PermissionRequest request) {
                permissions.cancelMediaRequest(request);
            }

            @Override
            public void onGeolocationPermissionsShowPrompt(String origin,
                                                           GeolocationPermissions.Callback callback) {
                permissions.onLocationRequest(origin, callback);
            }

            @Override
            public void onGeolocationPermissionsHidePrompt() {
                permissions.cancelLocationRequest();
            }

            @Override
            public boolean onJsAlert(WebView view, String url, String message, JsResult result) {
                new AlertDialog.Builder(MainActivity.this)
                    .setMessage(message)
                    .setPositiveButton("OK", (dialog, button) -> result.confirm())
                    .setOnCancelListener(dialog -> result.cancel())
                    .show();
                return true;
            }

            @Override
            public boolean onJsConfirm(WebView view, String url, String message, JsResult result) {
                new AlertDialog.Builder(MainActivity.this)
                    .setMessage(message)
                    .setPositiveButton("OK", (dialog, button) -> result.confirm())
                    .setNegativeButton("Cancel", (dialog, button) -> result.cancel())
                    .setOnCancelListener(dialog -> result.cancel())
                    .show();
                return true;
            }

            @Override
            public boolean onJsPrompt(WebView view, String url, String message,
                                      String defaultValue, JsPromptResult result) {
                EditText input = new EditText(MainActivity.this);
                input.setText(defaultValue);
                new AlertDialog.Builder(MainActivity.this)
                    .setMessage(message)
                    .setView(input)
                    .setPositiveButton("OK", (dialog, button) -> result.confirm(input.getText().toString()))
                    .setNegativeButton("Cancel", (dialog, button) -> result.cancel())
                    .setOnCancelListener(dialog -> result.cancel())
                    .show();
                return true;
            }

            @Override
            public void onShowCustomView(View view, CustomViewCallback callback) {
                if (customView != null) {
                    onHideCustomView();
                    return;
                }
                customView = view;
                customViewCallback = callback;
                ViewGroup decor = (ViewGroup) getWindow().getDecorView();
                decor.addView(view, new FrameLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
            }

            @Override
            public void onHideCustomView() {
                if (customView == null) return;
                ViewGroup decor = (ViewGroup) getWindow().getDecorView();
                decor.removeView(customView);
                customView = null;
                if (customViewCallback != null) {
                    customViewCallback.onCustomViewHidden();
                    customViewCallback = null;
                }
            }
        });
        webView.setDownloadListener((url, agent, disposition, mime, length) -> {
            if (url == null) return;
            if (NETWORK_ENABLED && url.startsWith("https://") && !isAppOrigin(Uri.parse(url))) {
                confirmHttpsDownload(url, agent, disposition, mime);
            } else if (isAppPage(webView.getUrl()) &&
                    (url.startsWith("blob:") || url.startsWith("data:"))) {
                fetchLocalDownload(url);
            }
        });
        if (savedInstanceState == null || webView.restoreState(savedInstanceState) == null) {
            webView.loadUrl(APP_URL);
        }
    }

    static boolean isAppOrigin(Uri url) {
        return url != null && "https".equals(url.getScheme()) &&
            "appassets.androidplatform.net".equals(url.getEncodedAuthority());
    }

    String currentPage() {
        return webView.getUrl();
    }

    boolean isDisplayingAppPage() {
        return !isFinishing() && !isDestroyed() && isAppPage(currentPage());
    }

    private static boolean isAppPage(String address) {
        if (address == null) return false;
        Uri url = Uri.parse(address);
        if (!isAppOrigin(url)) return false;
        String path = url.getPath();
        if (siteAsset(path) == null) return false;
        String extension = extension(path);
        return "html".equals(extension) || "htm".equals(extension) || path.endsWith("/") ||
            (SPA_FALLBACK && extension.isEmpty());
    }

    private static String siteAsset(String path) {
        if (path == null || !path.startsWith("/") || path.indexOf('\\') >= 0 ||
                path.indexOf(0) >= 0) return null;
        String relative = path.substring(1);
        if (relative.isEmpty()) return Uri.decode(ENTRY_PATH.substring(1));
        for (String segment : relative.split("/")) {
            if (segment.isEmpty() || segment.startsWith(".")) return null;
        }
        return relative.endsWith("/") ? relative + "index.html" : relative;
    }

    private static String extension(String path) {
        int dot = path.lastIndexOf('.');
        return dot > path.lastIndexOf('/') ? path.substring(dot + 1).toLowerCase(Locale.ROOT) : "";
    }

    private WebResourceResponse serveLocalRequest(WebResourceRequest request) {
        if (!"GET".equals(request.getMethod())) return statusResponse(405, "Method Not Allowed");
        String path = request.getUrl().getPath();
        String asset = siteAsset(path);
        if (asset == null) return statusResponse(404, "Not Found");
        try {
            return openSiteAsset(asset);
        } catch (IOException missing) {
            if (SPA_FALLBACK && request.isForMainFrame() && extension(path).isEmpty()) {
                try {
                    return openSiteAsset(Uri.decode(ENTRY_PATH.substring(1)));
                } catch (IOException e) {
                    Log.e(TAG, "Could not open the app entry page", e);
                }
            }
            return statusResponse(404, "Not Found");
        }
    }

    private WebResourceResponse openSiteAsset(String asset) throws IOException {
        String mime = mimeType(asset);
        String encoding = (mime.startsWith("text/") || mime.contains("json") ||
            mime.equals("application/javascript") || mime.equals("image/svg+xml")) ? "UTF-8" : null;
        return new WebResourceResponse(mime, encoding, 200, "OK",
            Collections.singletonMap("Permissions-Policy",
                "camera=(self), microphone=(self), geolocation=(self), clipboard-read=(self), clipboard-write=(self), fullscreen=(self)"),
            getAssets().open("site/" + asset));
    }

    private static String mimeType(String asset) {
        String extension = extension(asset);
        switch (extension) {
            case "js":
            case "mjs":
                return "application/javascript";
            case "webmanifest":
                return "application/manifest+json";
            case "wasm":
                return "application/wasm";
            case "avif":
                return "image/avif";
            case "woff2":
                return "font/woff2";
            default:
                String type = MimeTypeMap.getSingleton().getMimeTypeFromExtension(extension);
                return type != null ? type : "application/octet-stream";
        }
    }

    private static WebResourceResponse statusResponse(int status, String reason) {
        return new WebResourceResponse("text/plain", "UTF-8", status, reason, Collections.emptyMap(),
            new ByteArrayInputStream(reason.getBytes(StandardCharsets.UTF_8)));
    }

    // The bundled app and its isolated previews require JavaScript.
    @SuppressLint("SetJavaScriptEnabled")
    private static void configureWebView(WebSettings settings) {
        settings.setJavaScriptEnabled(true);
        settings.setAllowFileAccess(false);
        settings.setAllowContentAccess(false);
        settings.setAllowFileAccessFromFileURLs(false);
        settings.setAllowUniversalAccessFromFileURLs(false);
        settings.setMixedContentMode(WebSettings.MIXED_CONTENT_NEVER_ALLOW);
    }

    private String readBridge() throws IOException {
        try (InputStream stream = getAssets().open("bridge.js")) {
            return new String(readBounded(stream), StandardCharsets.UTF_8);
        }
    }

    @SuppressLint("RequiresFeature")
    private boolean installBridge() {
        if (!WebViewFeature.isFeatureSupported(WebViewFeature.WEB_MESSAGE_LISTENER)) {
            return false;
        }
        WebViewCompat.addWebMessageListener(webView, "AndroidNative",
            Collections.singleton(APP_ORIGIN), (view, message, origin, isMainFrame, reply) -> {
                if (isMainFrame && isAppOrigin(origin) && isAppPage(view.getUrl())) {
                    handleBridgeMessage(message.getData());
                }
            });
        if (WebViewFeature.isFeatureSupported(WebViewFeature.DOCUMENT_START_SCRIPT)) {
            try {
                WebViewCompat.addDocumentStartJavaScript(
                    webView, readBridge(), Collections.singleton(APP_ORIGIN)
                );
                return false;
            } catch (IOException e) {
                Log.e(TAG, "Could not read the app bridge", e);
            }
        }
        return true;
    }

    private void handleBridgeMessage(String message) {
        if (message == null || message.length() > MAX_BRIDGE_CHARS) {
            toast("The file is too large");
            return;
        }
        try {
            JSONObject request = new JSONObject(message);
            String data = request.getString("data");
            switch (request.getString("action")) {
                case "preview":
                    if (!isFinishing() && !isDestroyed()) showPreview(data);
                    break;
                case "toast":
                    toast(data.substring(0, Math.min(200, data.length())));
                    break;
                case "base64":
                    queueDownload(() -> {
                        int comma = data.indexOf(',');
                        byte[] bytes = Base64.decode(comma >= 0 ? data.substring(comma + 1) : data, Base64.DEFAULT);
                        saveBytes(bytes, request.optString("name"), request.optString("mime"));
                    });
                    break;
                case "text":
                    queueDownload(() -> saveBytes(data.getBytes(StandardCharsets.UTF_8),
                        request.optString("name", "download.txt"), request.optString("mime", "text/plain")));
                    break;
                default:
                    break;
            }
        } catch (JSONException e) {
            Log.w(TAG, "Invalid app bridge message", e);
        }
    }

    private void fetchLocalDownload(String url) {
        if (url.length() > MAX_BRIDGE_CHARS) {
            toast("The file is too large");
            return;
        }
        webView.evaluateJavascript("if (window.Android) Android.fetchDownload(" +
            JSONObject.quote(url) + ");", null);
    }

    private void showPreview(String html) {
        if (previewDialog != null) previewDialog.dismiss();
        WebView preview = new WebView(this);
        configureWebView(preview.getSettings());
        preview.setWebViewClient(new WebViewClient() {
            @Override
            public boolean shouldOverrideUrlLoading(WebView view, WebResourceRequest request) {
                return !NETWORK_ENABLED || !"https".equals(request.getUrl().getScheme());
            }
        });
        FrameLayout container = new FrameLayout(this);
        container.addView(preview, new FrameLayout.LayoutParams(
            FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));
        previewDialog = new AlertDialog.Builder(this)
            .setTitle("Live Preview")
            .setView(container)
            .setPositiveButton("Close", null)
            .create();
        previewDialog.setOnDismissListener(dialog -> {
            container.removeView(preview);
            preview.destroy();
            previewDialog = null;
        });
        previewDialog.show();
        if (previewDialog.getWindow() != null) {
            previewDialog.getWindow().setLayout(FrameLayout.LayoutParams.MATCH_PARENT,
                (int) (getResources().getDisplayMetrics().heightPixels * 0.92));
        }
        preview.loadData(Base64.encodeToString(html.getBytes(StandardCharsets.UTF_8), Base64.NO_WRAP),
            "text/html; charset=UTF-8", "base64");
    }

    private void openExternalLink(Uri url) {
        String scheme = url.getScheme();
        if (scheme == null) return;
        String action;
        switch (scheme) {
            case "tel":
                action = Intent.ACTION_DIAL;
                break;
            case "mailto":
                action = Intent.ACTION_SENDTO;
                break;
            case "http":
            case "whatsapp":
            case "upi":
            case "tg":
            case "geo":
            case "market":
                action = Intent.ACTION_VIEW;
                break;
            default:
                return;
        }
        try {
            startActivity(new Intent(action, url).addCategory(Intent.CATEGORY_BROWSABLE));
        } catch (ActivityNotFoundException | SecurityException e) {
            toast("No app can open this link");
        }
    }

    private interface Download {
        void run() throws IOException;
    }

    private void queueDownload(Download download) {
        try {
            downloads.execute(() -> {
                try {
                    download.run();
                } catch (IOException | RuntimeException e) {
                    Log.w(TAG, "Download failed", e);
                    toast("Download failed");
                }
            });
        } catch (RejectedExecutionException e) {
            toast("Please wait for the current downloads");
        }
    }

    private static byte[] readBounded(InputStream input) throws IOException {
        ByteArrayOutputStream output = new ByteArrayOutputStream();
        byte[] buffer = new byte[8192];
        int count;
        while ((count = input.read(buffer)) != -1) {
            if (count > MAX_DOWNLOAD_BYTES - output.size()) throw new IOException("File too large");
            output.write(buffer, 0, count);
        }
        return output.toByteArray();
    }

    private void confirmHttpsDownload(String url, String agent, String disposition, String mime) {
        if (downloadDialog != null || isFinishing() || isDestroyed()) return;
        String host = Uri.parse(url).getHost();
        if (host == null) return;
        downloadDialog = new AlertDialog.Builder(this)
            .setTitle("Download file?")
            .setMessage("From " + host)
            .setPositiveButton("Download", (dialog, button) ->
                queueDownload(() -> downloadHttps(url, agent, disposition, mime)))
            .setNegativeButton("Cancel", null)
            .create();
        downloadDialog.setOnDismissListener(dialog -> downloadDialog = null);
        downloadDialog.show();
    }

    private void downloadHttps(String address, String agent, String disposition, String mime)
            throws IOException {
        URL url = new URL(address);
        for (int redirect = 0; redirect <= 5; redirect++) {
            if (!"https".equals(url.getProtocol()) || url.getUserInfo() != null ||
                    "appassets.androidplatform.net".equalsIgnoreCase(url.getHost())) {
                throw new IOException("Invalid download URL");
            }
            HttpURLConnection connection = (HttpURLConnection) url.openConnection();
            try {
                connection.setConnectTimeout(15000);
                connection.setReadTimeout(15000);
                connection.setInstanceFollowRedirects(false);
                if (agent != null) connection.setRequestProperty("User-Agent", agent);
                int status = connection.getResponseCode();
                if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
                    String location = connection.getHeaderField("Location");
                    if (location == null) throw new IOException("Download redirect has no location");
                    url = new URL(url, location);
                    continue;
                }
                if (status < 200 || status >= 300) throw new IOException("HTTP " + status);
                String responseMime = connection.getContentType();
                if (responseMime != null) mime = responseMime;
                String responseDisposition = connection.getHeaderField("Content-Disposition");
                if (responseDisposition != null) disposition = responseDisposition;
                try (InputStream input = connection.getInputStream()) {
                    saveBytes(readBounded(input), URLUtil.guessFileName(url.toString(), disposition, mime), mime);
                }
                return;
            } finally {
                connection.disconnect();
            }
        }
        throw new IOException("Too many download redirects");
    }

    private void saveBytes(byte[] bytes, String fileName, String mimeType) throws IOException {
        if (bytes.length > MAX_DOWNLOAD_BYTES) throw new IOException("File too large");
        String safeName = fileName.replaceAll("[/\\\\:\\p{Cntrl}]", "_").trim();
        if (safeName.isEmpty() || ".".equals(safeName) || "..".equals(safeName)) safeName = "download.bin";
        String mime = mimeType.split(";", 2)[0].trim().toLowerCase(Locale.ROOT);
        String safeMime = mime.matches("[a-z0-9!#$&^_.+\\-]+/[a-z0-9!#$&^_.+\\-]+")
            ? mime : "application/octet-stream";

        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q) {
            String title = safeName;
            runOnUiThread(() -> promptForSave(bytes, title, safeMime));
            return;
        }
        ContentResolver resolver = getContentResolver();
        ContentValues values = new ContentValues();
        values.put(MediaStore.Downloads.DISPLAY_NAME, safeName);
        values.put(MediaStore.Downloads.MIME_TYPE, safeMime);
        values.put(MediaStore.Downloads.IS_PENDING, 1);
        Uri uri = resolver.insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, values);
        if (uri == null) throw new IOException("Could not create file in Downloads");
        boolean published = false;
        try {
            writeBytes(uri, bytes);
            values.clear();
            values.put(MediaStore.Downloads.IS_PENDING, 0);
            published = resolver.update(uri, values, null, null) == 1;
            if (!published) throw new IOException("Could not publish download");
        } finally {
            if (!published) resolver.delete(uri, null, null);
        }
        toast("Saved to Downloads: " + safeName);
    }

    private void promptForSave(byte[] bytes, String name, String mime) {
        if (isFinishing() || isDestroyed()) return;
        if (pendingSave != null) {
            toast("Finish saving the current file first");
            return;
        }
        Intent save = new Intent(Intent.ACTION_CREATE_DOCUMENT)
            .addCategory(Intent.CATEGORY_OPENABLE)
            .setType(mime)
            .putExtra(Intent.EXTRA_TITLE, name);
        try {
            startActivityForResult(save, SAVE_FILE);
            pendingSave = bytes;
        } catch (ActivityNotFoundException | SecurityException e) {
            toast("File save dialog unavailable");
        }
    }

    private void writeBytes(Uri uri, byte[] bytes) throws IOException {
        try (OutputStream output = getContentResolver().openOutputStream(uri, "wt")) {
            if (output == null) throw new IOException("Could not open the selected file");
            output.write(bytes);
        }
    }

    boolean grantedDocument(Uri uri, int access) {
        if (uri == null || !ContentResolver.SCHEME_CONTENT.equals(uri.getScheme()) ||
                uri.getAuthority() == null) return false;
        ProviderInfo provider = getPackageManager().resolveContentProvider(uri.getAuthority(), 0);
        if (provider != null && getPackageName().equals(provider.packageName)) return false;
        return checkUriPermission(uri, Process.myPid(), Process.myUid(), access)
            == PackageManager.PERMISSION_GRANTED;
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request == WebFileChooser.REQUEST_CODE) {
            fileChooser.onResult(result, data);
        } else if (request == SAVE_FILE && pendingSave != null) {
            byte[] bytes = pendingSave;
            pendingSave = null;
            if (result == RESULT_OK && data != null) {
                Uri uri = data.getData();
                if (grantedDocument(uri, Intent.FLAG_GRANT_WRITE_URI_PERMISSION)) {
                    queueDownload(() -> {
                        writeBytes(uri, bytes);
                        toast("File saved");
                    });
                } else {
                    toast("The selected file could not be opened");
                }
            }
        }
    }

    @Override
    public void onRequestPermissionsResult(int request, String[] names, int[] results) {
        super.onRequestPermissionsResult(request, names, results);
        if (request == WebPermissions.REQUEST_CODE) permissions.onRuntimeResult();
    }

    void toast(String message) {
        runOnUiThread(() -> {
            if (!isFinishing() && !isDestroyed()) {
                Toast.makeText(this, message, Toast.LENGTH_LONG).show();
            }
        });
    }

    @Override
    protected void onSaveInstanceState(Bundle state) {
        super.onSaveInstanceState(state);
        webView.saveState(state);
    }

    @Override
    public void onBackPressed() {
        if (customView != null) webView.getWebChromeClient().onHideCustomView();
        else if (webView.canGoBack()) webView.goBack();
        else super.onBackPressed();
    }

    @Override
    protected void onDestroy() {
        fileChooser.finish(null);
        permissions.dispose();
        if (previewDialog != null) previewDialog.dismiss();
        if (downloadDialog != null) downloadDialog.dismiss();
        pendingSave = null;
        downloads.shutdownNow();
        if (webView.getParent() instanceof android.view.ViewGroup) {
            ((android.view.ViewGroup) webView.getParent()).removeView(webView);
        }
        webView.destroy();
        super.onDestroy();
    }
}

