package com.example.webapp.template;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.ClipData;
import android.content.Intent;
import android.net.Uri;
import android.provider.DocumentsContract;
import android.provider.MediaStore;
import android.webkit.MimeTypeMap;
import android.webkit.ValueCallback;
import android.webkit.WebChromeClient.FileChooserParams;

import androidx.core.content.FileProvider;

import java.io.File;
import java.io.IOException;
import java.util.LinkedHashSet;
import java.util.Locale;
import java.util.Set;
import java.util.concurrent.TimeUnit;

final class WebFileChooser {
    static final int REQUEST_CODE = 1001;
    // The WebView reports this mode on platforms with folder chooser support.
    private static final int MODE_OPEN_FOLDER = 2;
    private static final int READ = Intent.FLAG_GRANT_READ_URI_PERMISSION;
    private static final int WRITE = Intent.FLAG_GRANT_WRITE_URI_PERMISSION;

    private final MainActivity activity;
    private final WebPermissions permissions;
    private ValueCallback<Uri[]> callback;
    private String page;
    private int mode;
    private File captureFile;
    private Uri captureUri;

    WebFileChooser(MainActivity activity, WebPermissions permissions) {
        this.activity = activity;
        this.permissions = permissions;
    }

    boolean open(FileChooserParams params, ValueCallback<Uri[]> result) {
        if (!activity.isDisplayingAppPage() || callback != null) {
            result.onReceiveValue(null);
            return true;
        }
        callback = result;
        page = activity.currentPage();
        mode = params.getMode();
        Set<String> types = acceptTypes(params.getAcceptTypes());
        String capture = mode == FileChooserParams.MODE_OPEN && params.isCaptureEnabled()
            ? captureKind(types) : null;
        if (capture != null) {
            permissions.authorizeCapture(allowed -> {
                if (callback != result) return;
                if (!samePage()) finish(null);
                else if (!allowed || !launchCapture(capture)) launchPicker(params, types);
            });
        } else {
            launchPicker(params, types);
        }
        return true;
    }

    private static Set<String> acceptTypes(String[] accepted) {
        Set<String> types = new LinkedHashSet<>();
        if (accepted != null) {
            for (String entry : accepted) {
                if (entry == null) continue;
                for (String value : entry.split(",")) {
                    String type = value.trim().toLowerCase(Locale.ROOT);
                    if ("*/*".equals(type)) return new LinkedHashSet<>();
                    if (type.startsWith(".")) {
                        type = MimeTypeMap.getSingleton().getMimeTypeFromExtension(type.substring(1));
                    }
                    if (type != null && type.matches("[a-z0-9!#$&^_.+\\-]+/([a-z0-9!#$&^_.+\\-]+|\\*)")) {
                        types.add(type);
                    }
                }
            }
        }
        return types;
    }

    private static String mimeGroup(Set<String> types) {
        String group = null;
        for (String type : types) {
            String family = type.substring(0, type.indexOf('/'));
            if (group == null) group = family;
            else if (!group.equals(family)) return "*";
        }
        return group == null ? "*" : group;
    }

    private static String captureKind(Set<String> types) {
        String group = mimeGroup(types);
        if (!"image".equals(group) && !"video".equals(group)) return null;
        // The system capture intents below produce JPEG photos and MP4 videos.
        if (types.contains(group + "/*") || types.contains("image".equals(group) ? "image/jpeg" : "video/mp4")) {
            return group;
        }
        return null;
    }

    private void launchPicker(FileChooserParams params, Set<String> types) {
        Intent intent;
        if (mode == MODE_OPEN_FOLDER) {
            intent = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE).addFlags(READ);
        } else {
            boolean saving = mode == FileChooserParams.MODE_SAVE;
            intent = new Intent(saving ? Intent.ACTION_CREATE_DOCUMENT : Intent.ACTION_OPEN_DOCUMENT)
                .addCategory(Intent.CATEGORY_OPENABLE)
                .addFlags(saving ? READ | WRITE : READ)
                .setType(types.size() == 1 ? types.iterator().next() : mimeGroup(types) + "/*");
            if (types.size() > 1) intent.putExtra(Intent.EXTRA_MIME_TYPES, types.toArray(new String[0]));
            if (mode == FileChooserParams.MODE_OPEN_MULTIPLE) {
                intent.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
            } else if (saving && params.getFilenameHint() != null) {
                intent.putExtra(Intent.EXTRA_TITLE, params.getFilenameHint());
            }
        }
        try {
            activity.startActivityForResult(intent, REQUEST_CODE);
        } catch (ActivityNotFoundException | SecurityException e) {
            finish(null);
            activity.toast("File picker unavailable");
        }
    }

    private boolean launchCapture(String kind) {
        boolean photo = "image".equals(kind);
        File directory = new File(activity.getCacheDir(), "web-capture");
        if (!directory.isDirectory() && !directory.mkdir()) return false;
        File[] expired = directory.listFiles(file ->
            file.lastModified() < System.currentTimeMillis() - TimeUnit.DAYS.toMillis(1));
        if (expired != null) {
            for (File file : expired) file.delete();
        }
        try {
            captureFile = File.createTempFile(photo ? "photo-" : "video-", photo ? ".jpg" : ".mp4", directory);
            captureUri = FileProvider.getUriForFile(activity, activity.getPackageName() + ".webcapture", captureFile);
            Intent intent = new Intent(photo ? MediaStore.ACTION_IMAGE_CAPTURE : MediaStore.ACTION_VIDEO_CAPTURE)
                .putExtra(MediaStore.EXTRA_OUTPUT, captureUri)
                .addFlags(READ | WRITE);
            intent.setClipData(ClipData.newRawUri("Capture output", captureUri));
            activity.startActivityForResult(intent, REQUEST_CODE);
            return true;
        } catch (IOException | ActivityNotFoundException | IllegalArgumentException | SecurityException e) {
            clearCapture(false);
            return false;
        }
    }

    void onResult(int result, Intent data) {
        if (callback == null) return;
        if (result != Activity.RESULT_OK || !samePage()) {
            finish(null);
            return;
        }
        if (captureUri != null) {
            if (captureFile.length() == 0) {
                finish(null);
            } else {
                Uri captured = captureUri;
                clearCapture(true);
                finish(new Uri[]{captured});
            }
            return;
        }

        Set<Uri> selected = new LinkedHashSet<>();
        if (data != null && mode == FileChooserParams.MODE_OPEN_MULTIPLE && data.getClipData() != null) {
            ClipData clip = data.getClipData();
            for (int index = 0; index < clip.getItemCount(); index++) {
                addDocument(selected, clip.getItemAt(index).getUri());
            }
        } else if (data != null) {
            addDocument(selected, data.getData());
        }
        finish(selected.isEmpty() ? null : selected.toArray(new Uri[0]));
    }

    private void addDocument(Set<Uri> selected, Uri uri) {
        int access = mode == FileChooserParams.MODE_SAVE ? WRITE : READ;
        if (activity.grantedDocument(uri, access) &&
                (mode != MODE_OPEN_FOLDER || DocumentsContract.isTreeUri(uri))) selected.add(uri);
    }

    private boolean samePage() {
        return activity.isDisplayingAppPage() && page.equals(activity.currentPage());
    }

    private void clearCapture(boolean keep) {
        if (captureUri != null) activity.revokeUriPermission(captureUri, READ | WRITE);
        if (captureFile != null && !keep) captureFile.delete();
        captureUri = null;
        captureFile = null;
    }

    void finish(Uri[] result) {
        clearCapture(false);
        ValueCallback<Uri[]> old = callback;
        callback = null;
        page = null;
        if (old != null) old.onReceiveValue(result);
    }
}

