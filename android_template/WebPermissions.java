package com.example.webapp.template;

import android.Manifest;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.webkit.GeolocationPermissions;
import android.webkit.PermissionRequest;

import java.util.LinkedHashSet;
import java.util.Set;
import java.util.function.Consumer;

final class WebPermissions {
    static final int REQUEST_CODE = 1003;
    private static final boolean CAMERA = /* CAMERA */ false;
    private static final boolean MICROPHONE = /* MICROPHONE */ false;
    static final boolean LOCATION = /* LOCATION */ false;

    private final MainActivity activity;
    private PermissionRequest mediaRequest;
    private GeolocationPermissions.Callback locationRequest;
    private Runnable runtimeResult;

    WebPermissions(MainActivity activity) {
        this.activity = activity;
    }

    void onMediaRequest(PermissionRequest request) {
        if (!trusted(request.getOrigin()) || mediaRequest != null) {
            request.deny();
            return;
        }
        Set<String> required = new LinkedHashSet<>();
        for (String resource : request.getResources()) {
            if (CAMERA && PermissionRequest.RESOURCE_VIDEO_CAPTURE.equals(resource)) {
                required.add(Manifest.permission.CAMERA);
            } else if (MICROPHONE && PermissionRequest.RESOURCE_AUDIO_CAPTURE.equals(resource)) {
                required.add(Manifest.permission.RECORD_AUDIO);
            } else {
                request.deny();
                return;
            }
        }
        if (required.isEmpty()) {
            request.deny();
            return;
        }
        String[] permissions = required.toArray(new String[0]);
        mediaRequest = request;
        requestAndroidPermissions(permissions, () -> {
            if (mediaRequest != request) return;
            mediaRequest = null;
            if (trusted(request.getOrigin()) && allGranted(permissions)) request.grant(request.getResources());
            else request.deny();
        });
    }

    void cancelMediaRequest(PermissionRequest request) {
        if (mediaRequest == request) mediaRequest = null;
    }

    void onLocationRequest(String origin, GeolocationPermissions.Callback callback) {
        Uri uri = Uri.parse(origin);
        if (!LOCATION || !trusted(uri) || locationRequest != null) {
            callback.invoke(origin, false, false);
            return;
        }
        locationRequest = callback;
        Runnable complete = () -> {
            if (locationRequest != callback) return;
            locationRequest = null;
            callback.invoke(origin, trusted(uri) && granted(Manifest.permission.ACCESS_COARSE_LOCATION), false);
        };
        if (granted(Manifest.permission.ACCESS_COARSE_LOCATION)) {
            complete.run();
        } else {
            requestAndroidPermissions(new String[] {
                Manifest.permission.ACCESS_COARSE_LOCATION, Manifest.permission.ACCESS_FINE_LOCATION
            }, complete);
        }
    }

    void cancelLocationRequest() {
        locationRequest = null;
    }

    void authorizeCapture(Consumer<Boolean> result) {
        if (!CAMERA) {
            result.accept(true);
            return;
        }
        requestAndroidPermissions(new String[] {Manifest.permission.CAMERA},
            () -> result.accept(granted(Manifest.permission.CAMERA)));
    }

    private boolean trusted(Uri origin) {
        return MainActivity.isAppOrigin(origin) && activity.isDisplayingAppPage();
    }

    private boolean granted(String permission) {
        return activity.checkSelfPermission(permission) == PackageManager.PERMISSION_GRANTED;
    }

    private boolean allGranted(String[] permissions) {
        for (String permission : permissions) {
            if (!granted(permission)) return false;
        }
        return true;
    }

    private void requestAndroidPermissions(String[] permissions, Runnable complete) {
        if (allGranted(permissions) || runtimeResult != null || activity.isFinishing()) {
            complete.run();
            return;
        }
        runtimeResult = complete;
        activity.requestPermissions(permissions, REQUEST_CODE);
    }

    void onRuntimeResult() {
        Runnable complete = runtimeResult;
        runtimeResult = null;
        if (complete != null) complete.run();
    }

    void dispose() {
        runtimeResult = null;
        if (mediaRequest != null) mediaRequest.deny();
        mediaRequest = null;
        locationRequest = null;
    }
}

