# ColorX 60→120 + 165Hz

An LSPosed module for OnePlus 15 / ColorOS 17 targeting `system_server` and `com.android.settings`. Package: `com.colorx.fix`; Xposed API 102. It also exposes a native 120 FPS option for CN Genshin Impact while preserving the existing 24 / 30 / 45 / 60 FPS option.

## RootGuard Hooks (v1.0)

- `com.android.server.oplus.heimdall.HeimdallService#isRootEnable()Z` -> `false`
- `com.android.server.oplus.heimdall.service.RootService#isRoot(String)Z` -> `false`
- `com.android.server.oplus.heimdall.root.RootDetector#checkDeviceRootStatus(ICheckRootCallback)` -> callback `false`
- `com.android.server.app.features.GameColorx#isVerySafe(String)Z` -> `false`

These hooks stop the ColorX graphics capability provider from zeroing OFRC capabilities
when OEM root detection is enabled. They do not patch Genshin, COSA, or Game Assistant directly.

## 165Hz Global Refresh Rate Hooks (v1.1)

- Settings: `com.oplus.settings.feature.display.ScreenRefreshUtils#getExtremeRefreshLevelRate()` returns `165` when the original value is `<= 120`, exposing `OP FPS Max 165 Hz` under “Refresh rate”.
- `system_server`: hooks `OplusRefreshRatePolicyImpl#forceMaxRefreshRateSettings`, `adjustRefreshForDefaultMax`, `SettingsObserver#onRefreshRateSettingChange`, `OplusRefreshRateConfigs#getDefaultRateId`, and `PreferredRefreshRateData` preferred/override rate getters so that selecting 165Hz applies globally while 120Hz/60Hz keep the original system behavior.

## Keyguard 165Hz Hooks (v1.2)

- `system_server`: hooks the synthetic bridge `OplusRefreshRatePolicyImpl#-$$Nest$mgetKeyguardRefreshRateId(OplusRefreshRatePolicyImpl)I` so `PickRefreshRateData` receives rateId `7` (165Hz) when global 165 mode is active. This is required because the private `getKeyguardRefreshRateId()` method can be inlined/bridged in ART.
- `system_server`: hooks `OplusRefreshRatePolicyImpl$PickRefreshRateData#getNormalModePickPreferredId(int)I` as a fallback; when global 165 mode is active and the method is in the keyguard path, it returns `7` while leaving all non-keyguard results untouched.
- Verified on device: BFU keyguard and FOD lock screen stay at `mActiveSfDisplayMode id=5 / 165.0Hz` (`POLICY_SYSTEM / CurrentModeId=5`, `PloliciesByRate {0=[],165=[1]}`); `POLICY_FOD@120` does not lower the rate.

## Build

### Requirements

`build.ps1` runs on Windows PowerShell 5.1+ / 7+.

- **JDK 17+** (`javac.exe`, `jar.exe`, `keytool.exe`): `JAVA_HOME`, `PATH`, or `-JdkHome`.
- **Android Build-Tools 35.0.x** (`aapt2.exe`, `d8.bat`, `zipalign.exe`, `apksigner.bat`): `ANDROID_HOME` / `ANDROID_SDK_ROOT` / `%LOCALAPPDATA%\Android\Sdk`, or `-BuildTools`.
- **Android platform 35** (`android.jar`): same SDK roots, or `-AndroidJar`.
- **libxposed API 102** (`libxposed-api-102.0.0-classes.jar`): `-XposedApiClasses` / `XPOSED_API_CLASSES`; otherwise downloads `api-102.0.0.aar` from Maven Central (`-NoDownload` disables).
- **Zig 0.13+** (`zig.exe`): required for the bundled native library.

Example using a normal Android SDK installation:

```powershell
$env:JAVA_HOME = 'C:\Program Files\Java\jdk-17'
$env:ANDROID_HOME = "$env:LOCALAPPDATA\Android\Sdk"
.\build.ps1
```

Example with explicit paths:

```powershell
.\build.ps1 `
  -JdkHome 'C:\Program Files\Java\jdk-17' `
  -BuildTools 'C:\Users\me\AppData\Local\Android\Sdk\build-tools\35.0.0' `
  -AndroidJar 'C:\Users\me\AppData\Local\Android\Sdk\platforms\android-35\android.jar'
```

If PowerShell blocks execution policy:

```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1
```

Output: `dist\ColorX-120fps-165Hz-v<versionName>.apk` (current build: `ColorX-120fps-165Hz-v1.2.apk`).

Signing: `signing\colorxfix.p12` (default password `android`, alias `colorxfix`; auto-generated if absent, overridable via `-Keystore` / `-KeystorePass` / `-KeyAlias` / `-KeyPass`). Reuse the same key to overwrite-install, or uninstall the old module first.

## Install

1. Copy `dist\ColorX-120fps-165Hz-v1.2.apk` to the device and install it normally.
2. Open LSPosed Manager.
3. Enable `ColorX 60→120 + 165Hz` (old cached titles may remain until a reboot refreshes LSPosed Manager).
4. Confirm scope includes `System Framework` (`system`) and `Settings` (`com.android.settings`).
5. Reboot. If hooks do not appear on the first boot (LSPosed module path cache race), reboot once more.

Verify after reboot:

```sh
adb shell "logcat -d | grep ColorXFix"
adb shell "cmd game ext gamecolorx getFeatures com.miHoYo.Yuanshen"
adb shell "logcat -d | grep -E 'safe check status|GameColorx'"
```

Expected:

- LSPosed/Xposed log contains 15 `system_server` `hooked ...` lines (4 RootGuard + 11 refresh-rate) plus `hook installation finished`, and the Settings hook after opening Settings; no `failed to hook`.
- `getFeatures` for Genshin is no longer an all-zero feature array.
- `GameSpaceUI.FrameInsertFeature` reports `isFeatureEnabled true` when Game Assistant loads.
