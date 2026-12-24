package com.oneplus120fps.rootguardfix;

import io.github.libxposed.api.XposedInterface;
import io.github.libxposed.api.XposedModule;
import io.github.libxposed.api.XposedModuleInterface;

import java.lang.reflect.Method;

public final class ColorXRootGuardModule extends XposedModule {
    private static final String TAG = "ColorXRootGuardFix";
    private static final int INFO = 4;
    private static final int WARN = 5;

    @Override
    public void onSystemServerStarting(XposedModuleInterface.SystemServerStartingParam param) {
        ClassLoader classLoader = param.getClassLoader();
        log(INFO, TAG, "system_server starting, installing ColorX root-guard hooks");

        hookFalse(classLoader,
                "com.android.server.oplus.heimdall.HeimdallService",
                "isRootEnable");
        hookFalse(classLoader,
                "com.android.server.oplus.heimdall.service.RootService",
                "isRoot",
                String.class);
        hookFalse(classLoader,
                "com.android.server.app.features.GameColorx",
                "isVerySafe",
                String.class);
        hookRootDetector(classLoader);

        log(INFO, TAG, "hook installation finished");
    }

    private void hookFalse(ClassLoader classLoader, String className, String methodName,
                           Class<?>... parameterTypes) {
        try {
            Class<?> targetClass = Class.forName(className, false, classLoader);
            Method targetMethod = targetClass.getDeclaredMethod(methodName, parameterTypes);
            targetMethod.setAccessible(true);

            hook(targetMethod)
                    .setPriority(PRIORITY_HIGHEST)
                    .setExceptionMode(XposedInterface.ExceptionMode.PROTECTIVE)
                    .intercept(new XposedInterface.Hooker() {
                        @Override
                        public Object intercept(XposedInterface.Chain chain) {
                            return Boolean.FALSE;
                        }
                    });

            log(INFO, TAG, "hooked " + className + "#" + methodName);
        } catch (Throwable throwable) {
            log(WARN, TAG, "failed to hook " + className + "#" + methodName, throwable);
        }
    }

    private void hookRootDetector(ClassLoader classLoader) {
        String detectorClassName = "com.android.server.oplus.heimdall.root.RootDetector";
        String callbackClassName = "com.android.server.oplus.heimdall.root.ICheckRootCallback";

        try {
            Class<?> detectorClass = Class.forName(detectorClassName, false, classLoader);
            Class<?> callbackClass = Class.forName(callbackClassName, false, classLoader);
            Method checkMethod = detectorClass.getDeclaredMethod(
                    "checkDeviceRootStatus", callbackClass);
            checkMethod.setAccessible(true);

            final Method notifyMethod = callbackClass.getDeclaredMethod(
                    "notifyRootStatus", boolean.class);
            notifyMethod.setAccessible(true);

            hook(checkMethod)
                    .setPriority(PRIORITY_HIGHEST)
                    .setExceptionMode(XposedInterface.ExceptionMode.PROTECTIVE)
                    .intercept(new XposedInterface.Hooker() {
                        @Override
                        public Object intercept(XposedInterface.Chain chain) throws Throwable {
                            Object callback = chain.getArg(0);
                            if (callback != null) {
                                notifyMethod.invoke(callback, Boolean.FALSE);
                            }
                            return null;
                        }
                    });

            log(INFO, TAG, "hooked " + detectorClassName + "#checkDeviceRootStatus");
        } catch (Throwable throwable) {
            log(WARN, TAG,
                    "failed to hook " + detectorClassName + "#checkDeviceRootStatus",
                    throwable);
        }
    }
}
