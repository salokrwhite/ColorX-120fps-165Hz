# ColorX RootGuard Fix

An LSPosed module targeting `system_server` for OnePlus 15 / ColorOS 17.

## Hooks

- `com.android.server.oplus.heimdall.HeimdallService#isRootEnable()Z` -> `false`
- `com.android.server.oplus.heimdall.service.RootService#isRoot(String)Z` -> `false`
- `com.android.server.oplus.heimdall.root.RootDetector#checkDeviceRootStatus(ICheckRootCallback)` -> callback `false`
- `com.android.server.app.features.GameColorx#isVerySafe(String)Z` -> `false`

These hooks stop the ColorX graphics capability provider from zeroing OFRC capabilities
when OEM root detection is enabled. They do not patch Genshin, COSA, or Game Assistant directly.

## Build

```powershell
.\build.ps1
```

The build script uses the portable JDK and Android build tools under
`..\120fps_diagnostics\toolchain`.

## Install

1. Copy `dist\ColorX-RootGuard-Fix-v1.0.apk` to the device and install it normally.
2. Open LSPosed Manager.
3. Enable `ColorX RootGuard Fix`.
4. Confirm scope includes `System Framework` (`system`).
5. Reboot, or restart `system_server`/device.

Verify after reboot:

```sh
adb shell "logcat -d | grep ColorXRootGuardFix"
adb shell "cmd game ext gamecolorx getFeatures com.miHoYo.Yuanshen"
adb shell "logcat -d | grep -E 'safe check status|GameColorx'"
```

Expected:

- LSPosed/Xposed log contains `hooked ...` lines for all four targets.
- `getFeatures` for Genshin is no longer an all-zero feature array.
- `GameSpaceUI.FrameInsertFeature` reports `isFeatureEnabled true` when Game Assistant loads.
