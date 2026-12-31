package com.colorx.fix;

import android.content.ContentResolver;
import android.content.Context;
import android.provider.Settings;

import io.github.libxposed.api.XposedInterface;
import io.github.libxposed.api.XposedModule;
import io.github.libxposed.api.XposedModuleInterface;

import java.lang.reflect.Field;
import java.lang.reflect.Method;

public final class ColorXRootGuardModule extends XposedModule {
    private static final String TAG = "ColorXFix";
    private static final int INFO = 4;
    private static final int WARN = 5;
    private static final String SETTINGS_PACKAGE = "com.android.settings";
    private static final String GENSHIN_PACKAGE = "com.miHoYo.Yuanshen";
    private static volatile boolean sGlobal165;
    private static volatile boolean sGlobal165Initialized;
    private static volatile boolean sKeyguardOverrideLogged;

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
        hookRefreshRateGlobal165(classLoader);

        log(INFO, TAG, "hook installation finished");
    }

    @Override
    public void onPackageReady(XposedModuleInterface.PackageReadyParam param) {
        String packageName = param.getPackageName();
        if (GENSHIN_PACKAGE.equals(packageName)) {
            log(INFO, TAG, "genshin package ready, enabling native 120 FPS");
            Genshin120Hook.installIfMainProcess(this, param.getClassLoader());
            return;
        }
        if (!SETTINGS_PACKAGE.equals(packageName)) {
            return;
        }
        log(INFO, TAG, "settings package ready, enabling 165Hz menu");
        hookSettingsExtremeRefresh(param.getClassLoader());
    }

    private void hookSettingsExtremeRefresh(ClassLoader classLoader) {
        String className = "com.oplus.settings.feature.display.ScreenRefreshUtils";
        try {
            Class<?> targetClass = Class.forName(className, false, classLoader);
            Method targetMethod = targetClass.getDeclaredMethod("getExtremeRefreshLevelRate");
            targetMethod.setAccessible(true);
            hook(targetMethod)
                    .setPriority(PRIORITY_HIGHEST)
                    .setExceptionMode(XposedInterface.ExceptionMode.PROTECTIVE)
                    .intercept(new XposedInterface.Hooker() {
                        @Override
                        public Object intercept(XposedInterface.Chain chain) throws Throwable {
                            Object result = chain.proceed();
                            if (result instanceof Integer && ((Integer) result) <= 120) {
                                log(INFO, TAG, "settings extreme refresh level override -> 165");
                                return 165;
                            }
                            return result;
                        }
                    });
            log(INFO, TAG, "hooked " + className + "#getExtremeRefreshLevelRate");
        } catch (Throwable throwable) {
            log(WARN, TAG, "failed to hook " + className + "#getExtremeRefreshLevelRate", throwable);
        }
    }

    private void hookRefreshRateGlobal165(ClassLoader classLoader) {
        try {
            Class<?> policyClass = Class.forName(
                    "com.android.server.wm.OplusRefreshRatePolicyImpl", false, classLoader);
            Method forceMax = policyClass.getDeclaredMethod("forceMaxRefreshRateSettings", int.class);
            forceMax.setAccessible(true);
            hook(forceMax)
                    .setPriority(PRIORITY_HIGHEST)
                    .setExceptionMode(XposedInterface.ExceptionMode.PROTECTIVE)
                    .intercept(new XposedInterface.Hooker() {
                        @Override
                        public Object intercept(XposedInterface.Chain chain) throws Throwable {
                            Object[] args = chain.getArgs().toArray(new Object[0]);
                            int mode = ((Integer) args[0]).intValue();
                            if (sGlobal165 && mode == 7) {
                                log(INFO, TAG, "refresh 165: skip WMS cap for mode 7");
                                return 7;
                            }
                            return chain.proceed(args);
                        }
                    });
            log(INFO, TAG, "hooked " + policyClass.getName() + "#forceMaxRefreshRateSettings");

            Method adjustDefaultMax = policyClass.getDeclaredMethod(
                    "adjustRefreshForDefaultMax", int.class, String.class);
            adjustDefaultMax.setAccessible(true);
            hook(adjustDefaultMax)
                    .setPriority(PRIORITY_HIGHEST)
                    .setExceptionMode(XposedInterface.ExceptionMode.PROTECTIVE)
                    .intercept(new XposedInterface.Hooker() {
                        @Override
                        public Object intercept(XposedInterface.Chain chain) throws Throwable {
                            Object[] args = chain.getArgs().toArray(new Object[0]);
                            if (sGlobal165) {
                                return args[0];
                            }
                            return chain.proceed(args);
                        }
                    });
            log(INFO, TAG, "hooked " + policyClass.getName() + "#adjustRefreshForDefaultMax");

            final Field policyContextField = policyClass.getDeclaredField("mContext");
            policyContextField.setAccessible(true);
            Method getPreferredMax = policyClass.getDeclaredMethod(
                    "getPreferredMaxRefreshRate", float.class);
            getPreferredMax.setAccessible(true);
            hook(getPreferredMax)
                    .setPriority(PRIORITY_HIGHEST)
                    .setExceptionMode(XposedInterface.ExceptionMode.PROTECTIVE)
                    .intercept(new XposedInterface.Hooker() {
                        @Override
                        public Object intercept(XposedInterface.Chain chain) throws Throwable {
                            if (!sGlobal165Initialized) {
                                sGlobal165Initialized = true;
                                try {
                                    Context context = (Context) policyContextField.get(chain.getThisObject());
                                    updateGlobal165FromContext(context);
                                } catch (Throwable throwable) {
                                    log(WARN, TAG, "failed to init refresh 165 state", throwable);
                                }
                            }
                            return chain.proceed();
                        }
                    });
            log(INFO, TAG, "hooked " + policyClass.getName() + "#getPreferredMaxRefreshRate");

            Method keyguardRate = policyClass.getDeclaredMethod("getKeyguardRefreshRateId");
            keyguardRate.setAccessible(true);
            hook(keyguardRate)
                    .setPriority(PRIORITY_HIGHEST)
                    .setExceptionMode(XposedInterface.ExceptionMode.PROTECTIVE)
                    .intercept(new XposedInterface.Hooker() {
                        @Override
                        public Object intercept(XposedInterface.Chain chain) throws Throwable {
                            if (sGlobal165) {
                                return 7;
                            }
                            return chain.proceed();
                        }
                    });
            log(INFO, TAG, "hooked " + policyClass.getName() + "#getKeyguardRefreshRateId");

            try {
                Method keyguardBridge = policyClass.getDeclaredMethod(
                        "-$$Nest$mgetKeyguardRefreshRateId", policyClass);
                keyguardBridge.setAccessible(true);
                hook(keyguardBridge)
                        .setPriority(PRIORITY_HIGHEST)
                        .setExceptionMode(XposedInterface.ExceptionMode.PROTECTIVE)
                        .intercept(new XposedInterface.Hooker() {
                            @Override
                            public Object intercept(XposedInterface.Chain chain) throws Throwable {
                                if (sGlobal165) {
                                    return 7;
                                }
                                return chain.proceed();
                            }
                        });
                log(INFO, TAG, "hooked " + policyClass.getName()
                        + "#-$$Nest$mgetKeyguardRefreshRateId");
            } catch (Throwable throwable) {
                log(WARN, TAG, "failed to hook " + policyClass.getName()
                        + "#-$$Nest$mgetKeyguardRefreshRateId", throwable);
            }

            try {
                Class<?> pickClass = Class.forName(
                        "com.android.server.wm.OplusRefreshRatePolicyImpl$PickRefreshRateData",
                        false, classLoader);
                final Method isKeyguardShown = pickClass.getDeclaredMethod("isKeyguardShown");
                isKeyguardShown.setAccessible(true);
                Method pickNormal = pickClass.getDeclaredMethod(
                        "getNormalModePickPreferredId", int.class);
                pickNormal.setAccessible(true);
                hook(pickNormal)
                        .setPriority(PRIORITY_HIGHEST)
                        .setExceptionMode(XposedInterface.ExceptionMode.PROTECTIVE)
                        .intercept(new XposedInterface.Hooker() {
                            @Override
                            public Object intercept(XposedInterface.Chain chain) throws Throwable {
                                Object result = chain.proceed();
                                if (!sGlobal165) {
                                    if (sKeyguardOverrideLogged) {
                                        sKeyguardOverrideLogged = false;
                                        log(INFO, TAG, "keyguard 165 override cleared");
                                    }
                                    return result;
                                }
                                if (result instanceof Integer
                                        && ((Integer) result).intValue() == 7) {
                                    return result;
                                }
                                boolean keyguardShown = false;
                                try {
                                    keyguardShown = Boolean.TRUE.equals(
                                            isKeyguardShown.invoke(chain.getThisObject()));
                                } catch (Throwable throwable) {
                                    log(WARN, TAG, "failed to query keyguard state", throwable);
                                }
                                if (keyguardShown) {
                                    if (!sKeyguardOverrideLogged) {
                                        sKeyguardOverrideLogged = true;
                                        log(INFO, TAG,
                                                "keyguard 165 override active, original result="
                                                        + result);
                                    }
                                    return 7;
                                }
                                if (sKeyguardOverrideLogged) {
                                    sKeyguardOverrideLogged = false;
                                    log(INFO, TAG, "keyguard 165 override cleared");
                                }
                                return result;
                            }
                        });
                log(INFO, TAG, "hooked " + pickClass.getName()
                        + "#getNormalModePickPreferredId");
            } catch (Throwable throwable) {
                log(WARN, TAG, "failed to hook PickRefreshRateData"
                        + "#getNormalModePickPreferredId", throwable);
            }

            Class<?> observerClass = Class.forName(
                    "com.android.server.wm.OplusRefreshRatePolicyImpl$SettingsObserver", false, classLoader);
            final Field contextField = observerClass.getDeclaredField("mContext");
            contextField.setAccessible(true);
            Method refreshChange = observerClass.getDeclaredMethod(
                    "onRefreshRateSettingChange", boolean.class);
            refreshChange.setAccessible(true);
            hook(refreshChange)
                    .setPriority(PRIORITY_HIGHEST)
                    .setExceptionMode(XposedInterface.ExceptionMode.PROTECTIVE)
                    .intercept(new XposedInterface.Hooker() {
                        @Override
                        public Object intercept(XposedInterface.Chain chain) throws Throwable {
                            updateGlobal165State(chain.getThisObject(), contextField);
                            Object result = chain.proceed();
                            updateGlobal165State(chain.getThisObject(), contextField);
                            return result;
                        }
                    });
            log(INFO, TAG, "hooked " + observerClass.getName() + "#onRefreshRateSettingChange");

            Class<?> configsClass = Class.forName(
                    "com.android.server.wm.OplusRefreshRateConfigs", false, classLoader);
            Method getDefaultRateId = configsClass.getDeclaredMethod("getDefaultRateId", int.class);
            getDefaultRateId.setAccessible(true);
            hook(getDefaultRateId)
                    .setPriority(PRIORITY_HIGHEST)
                    .setExceptionMode(XposedInterface.ExceptionMode.PROTECTIVE)
                    .intercept(new XposedInterface.Hooker() {
                        @Override
                        public Object intercept(XposedInterface.Chain chain) throws Throwable {
                            Object[] args = chain.getArgs().toArray(new Object[0]);
                            if (sGlobal165 && ((Integer) args[0]).intValue() == 7) {
                                return 7;
                            }
                            return chain.proceed(args);
                        }
                    });
            log(INFO, TAG, "hooked " + configsClass.getName() + "#getDefaultRateId");

            Class<?> preferredClass = Class.forName(
                    "com.android.server.wm.OplusRefreshRateConstants$PreferredRefreshRateData",
                    false, classLoader);
            hookPreferredRate(preferredClass, "getPreferredRefreshRateId",
                    new Class<?>[]{int.class});
            hookPreferredRate(preferredClass, "getPreferredRefreshRateId",
                    new Class<?>[]{int.class, int.class});
            hookPreferredRate(preferredClass, "getOverridePreferredRefreshRateId",
                    new Class<?>[]{int.class});
        } catch (Throwable throwable) {
            log(WARN, TAG, "failed to install refresh-rate global 165 hooks", throwable);
        }
    }

    private void hookPreferredRate(Class<?> targetClass, String methodName, Class<?>[] parameterTypes) {
        try {
            Method targetMethod = targetClass.getDeclaredMethod(methodName, parameterTypes);
            targetMethod.setAccessible(true);
            hook(targetMethod)
                    .setPriority(PRIORITY_HIGHEST)
                    .setExceptionMode(XposedInterface.ExceptionMode.PROTECTIVE)
                    .intercept(new XposedInterface.Hooker() {
                        @Override
                        public Object intercept(XposedInterface.Chain chain) throws Throwable {
                            if (sGlobal165) {
                                return 7;
                            }
                            return chain.proceed();
                        }
                    });
            log(INFO, TAG, "hooked " + targetClass.getName() + "#" + methodName);
        } catch (Throwable throwable) {
            log(WARN, TAG, "failed to hook " + targetClass.getName() + "#" + methodName, throwable);
        }
    }

    private void updateGlobal165State(Object observer, Field contextField) {
        try {
            Context context = (Context) contextField.get(observer);
            updateGlobal165FromContext(context);
        } catch (Throwable throwable) {
            log(WARN, TAG, "failed to update refresh 165 state", throwable);
        }
    }

    private void updateGlobal165FromContext(Context context) {
        if (context == null) {
            sGlobal165 = false;
            return;
        }
        try {
            ContentResolver resolver = context.getContentResolver();
            int key = Settings.Secure.getInt(
                    resolver, "oplus_customize_screen_refresh_rate", 0);
            int choice = Settings.Secure.getInt(
                    resolver, "choice_mode_rate", 0);
            boolean enabled = (key == 7 || key == 8) && choice == 165;
            if (sGlobal165 != enabled) {
                log(INFO, TAG, "refresh 165 global state=" + enabled
                        + " key=" + key + " choiceModeRate=" + choice);
            }
            sGlobal165 = enabled;
        } catch (Throwable throwable) {
            log(WARN, TAG, "failed to update refresh 165 state", throwable);
        }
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
