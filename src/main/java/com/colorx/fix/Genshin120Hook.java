package com.colorx.fix;

import android.app.Application;
import android.content.pm.ApplicationInfo;
import android.content.res.Resources;
import android.util.DisplayMetrics;
import android.view.Display;
import android.view.Surface;

import io.github.libxposed.api.XposedInterface;
import io.github.libxposed.api.XposedModule;

import java.io.File;
import java.lang.reflect.Method;
import java.util.concurrent.atomic.AtomicInteger;

final class Genshin120Hook {
    private static final String TARGET = "com.miHoYo.Yuanshen";
    private static final String TAG = "ColorXGenshin120";
    private static final int INFO = 4;
    private static final int WARN = 5;
    private static final float TARGET_FPS = 120.0f;

    private final XposedModule module;
    private final AtomicInteger logCount = new AtomicInteger();

    private static native void nativeInit(
            int width, int height, int maxWidth, int maxHeight);

    private Genshin120Hook(XposedModule module) {
        this.module = module;
    }

    static void installIfMainProcess(XposedModule module, ClassLoader classLoader) {
        String processName = Application.getProcessName();
        if (!TARGET.equals(processName)) {
            return;
        }

        Genshin120Hook hook = new Genshin120Hook(module);
        hook.log("loaded in " + processName);
        hook.hookDisplayRefreshRate();
        hook.hookSurfaceFrameRate();
        hook.loadNative();
    }

    private void hookDisplayRefreshRate() {
        String name = "Display.getRefreshRate";
        try {
            Method method = Display.class.getDeclaredMethod("getRefreshRate");
            method.setAccessible(true);
            module.hook(method)
                    .setPriority(XposedInterface.PRIORITY_HIGHEST)
                    .setExceptionMode(XposedInterface.ExceptionMode.PROTECTIVE)
                    .intercept(chain -> {
                        Object original = chain.proceed();
                        int count = logCount.incrementAndGet();
                        if (count <= 12) {
                            log("Display.getRefreshRate " + original
                                    + " -> " + TARGET_FPS);
                        }
                        return Float.valueOf(TARGET_FPS);
                    });
            log("hooked " + name);
        } catch (Throwable throwable) {
            log("failed to hook " + name, throwable);
        }
    }

    private void hookSurfaceFrameRate() {
        String name = "Surface.setFrameRate";
        try {
            Method method = Surface.class.getDeclaredMethod(
                    "setFrameRate", float.class, int.class);
            method.setAccessible(true);
            module.hook(method)
                    .setPriority(XposedInterface.PRIORITY_HIGHEST)
                    .setExceptionMode(XposedInterface.ExceptionMode.PROTECTIVE)
                    .intercept(chain -> {
                        Object[] args = chain.getArgs().toArray(new Object[0]);
                        int count = logCount.incrementAndGet();
                        if (count <= 12) {
                            log("Surface.setFrameRate " + args[0]
                                    + " -> " + TARGET_FPS);
                        }
                        args[0] = Float.valueOf(TARGET_FPS);
                        return chain.proceed(args);
                    });
            log("hooked " + name);
        } catch (Throwable throwable) {
            log("failed to hook " + name, throwable);
        }
    }

    private void loadNative() {
        try {
            ApplicationInfo moduleInfo = module.getModuleApplicationInfo();
            if (moduleInfo == null || moduleInfo.sourceDir == null) {
                throw new IllegalStateException("module application info unavailable");
            }

            File apk = new File(moduleInfo.sourceDir);
            File parent = apk.getParentFile();
            if (parent == null) {
                throw new IllegalStateException("module apk parent unavailable");
            }

            File library = new File(parent, "lib/arm64/libgpuopt.so");
            if (!library.isFile()) {
                throw new IllegalStateException(
                        "extracted native library not found: " + library);
            }

            System.load(library.getAbsolutePath());
            DisplayMetrics metrics = Resources.getSystem().getDisplayMetrics();
            int width = metrics.widthPixels;
            int height = metrics.heightPixels;
            nativeInit(width, height, Math.max(width, height), Math.min(width, height));
            log("native runtime loaded from " + library.getAbsolutePath());
        } catch (Throwable throwable) {
            log("native load failed", throwable);
        }
    }

    private void log(String message) {
        module.log(INFO, TAG, message);
    }

    private void log(String message, Throwable throwable) {
        module.log(WARN, TAG, message, throwable);
    }
}
