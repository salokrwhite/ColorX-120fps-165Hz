# OnePlus 15 原神 120fps 插帧恢复（ColorX RootGuard Fix）

一个面向一加 15 / ColorOS 17 的 LSPosed 模块，用于恢复设备已 root 时被 ColorOS 安全判定关闭的 **OFRC AI 60→120 插帧能力**。

> 非官方项目，与 OPPO、OnePlus、ColorOS、米哈游 / HoYoverse 均无关联。仅供个人学习、研究与自有设备的互操作调试使用。

## 简介

在已 root 的一加 15 上，ColorOS 的 `system_server` 会通过 Heimdall / ColorX 检测设备 root 状态。检测到 root 后，`GameColorx.getGamingFunctionCapability()` 直接返回 `0`，导致 COSA 和游戏助手拿不到 `GAME_OFRC_AI_20` 等图形能力位，游戏助手因此把“插帧”判定为不可用，原神无法开启 60→120 插帧。

本项目包含一个轻量 LSPosed 模块：

- 作用域仅为 `system`（`system_server`）。
- 在 `system_server` 启动时 Hook ColorOS 自己的 root 判定与 ColorX 能力门禁。
- 不修改原神、游戏助手或 COSA 的 APK、配置、数据库或进程。
- 不修改内核、SELinux、显示驱动或系统分区；停用模块并重启即可回退。

## 工作原理

修复后的能力调用链如下：

```text
GameColorx.getGamingFunctionCapability(pkg)
  └─ GameColorx.isVerySafe(pkg)            [Hook 返回 false]
       └─ HeimdallService.isRootEnable()    [Hook 返回 false]
            └─ RootService.isRoot(String)   [Hook 返回 false]
                 └─ RootDetector.checkDeviceRootStatus(callback)
                                            [Hook 直接回调 false]
```

模块包含 4 个 Hook，全部位于 `system_server` 的 ColorOS/欧加系统组件：

| 目标类（`system_server`） | 方法 | 模块行为 |
| --- | --- | --- |
| `com.android.server.oplus.heimdall.HeimdallService` | `isRootEnable()Z` | 返回 `false` |
| `com.android.server.oplus.heimdall.service.RootService` | `isRoot(String)Z` | 返回 `false` |
| `com.android.server.oplus.heimdall.root.RootDetector` | `checkDeviceRootStatus(ICheckRootCallback)V` | 直接调用回调 `notifyRootStatus(false)` |
| `com.android.server.app.features.GameColorx` | `isVerySafe(String)Z` | 返回 `false` |

能力门禁打开后，后续的 `OFRC_AI_20`（60→120）插帧仍由系统原有的 COSA / 游戏助手 / 显示管线完成。

### 没有 Hook 的对象

- `com.miHoYo.Yuanshen`（原神）：没有注入，也没有修改游戏文件或游戏内帧率设置。
- `com.oplus.games`（游戏助手）与 `com.oplus.cosa`：没有注入，也没有修改其配置或数据。
- SurfaceFlinger、内核、显示驱动、OFRC 算法：没有修改。

## 已验证环境

| 项目 | 验证版本 |
| --- | --- |
| 设备 | OnePlus 15（`PLK110`） |
| 系统 | `PLK110_17.0.2.301(CN01)`，Android 17 / API 37，安全补丁 `2026-12-01` |
| Root | KernelSU `3.3.0-175-gec2b6713` |
| LSPosed | `2.2.3 (7982)`，API 102 |
| 模块 | `ColorX-RootGuard-Fix v1.0`（`com.oneplus120fps.rootguardfix`，`versionCode=1`） |
| 游戏助手 | `com.oplus.games` `11.2.2`（`510020002`） |
| 增强服务 | `com.oplus.cosa` `17.0.54`（`17000054`） |
| 原神 | `com.miHoYo.Yuanshen` `7.3.0_49735282_49816948`（`1277`） |

在上述环境验证到的关键状态：

- ColorX 能力位：`getGamingFunctionCapability result ... api=vulkan, capability=1359`（修复前为 `0`；`1359` 是该系统版本的基线值，并非所有版本固定值）。
- COSA：`FRC_TRACE state pkg=com.miHoYo.Yuanshen enabled=true type=OFRC_AI_20 spec=60to120 reason=effective_open`。
- 游戏助手：`isSupportFrameInsertCosa: 1`、`isSupportUniqueFrameInsertCosa, result: true`、`totalFrameInsertEnable: true`、`frameInsertSpState: 1`。
- 底层图形控制：`gameoptHal ... mOfrcAIStatus: 1, mTargetFps: 60, mFrameInsertStatus: 1`。
- 显示状态：`PreferredFps: 120.0`，活动显示模式为 `120Hz`。

> 其他 ColorOS 版本、机型或后续 OTA 不保证直接可用，请按下方“系统更新后”一节复测。

## 安装

### 前置条件

- 已 root 且 Zygisk + LSPosed 正常工作的 OnePlus 15 / ColorOS 17 设备。
- 已启用 LSPosed 管理器，且 `System server: connected`。
- 使用自己构建的 APK 或项目 Releases 中提供的 APK（仓库不提交构建产物和签名密钥）。

### 使用预构建 APK 或自行构建

如有 `dist\ColorX-RootGuard-Fix-v1.0.apk`，可直接安装：

```powershell
adb install -r ColorX-RootGuard-Fix-v1.0.apk
```

如果从源码构建，请先完成下方“构建”步骤。

### 在 LSPosed 中启用

1. 打开 LSPosed 管理器，进入“模块”。
2. 启用 **ColorX RootGuard Fix**。
3. 确认作用域包含 **System Framework**（`system`）。
4. 重启设备（或重启 `system_server`）。

模块的 `scope.list` 声明了静态作用域 `system`，但仍需在 LSPosed 中启用模块并确认作用域。

## 验证

重启后先做只读检查。以下命令假设 `adb` 已在 `PATH` 中，设备已连接。

### 1. 检查 Hook 是否安装

```powershell
adb shell "su -c 'ls -t /data/adb/lspd/log/ | head -5'"
adb shell "su -c 'grep -E \"ColorXRootGuardFix|root-guard hooks|hooked|failed to hook|hook installation finished\" /data/adb/lspd/log/verbose_*.log | tail -30'"
```

预期在最新日志中看到 4 条 `hooked ...` 以及 `hook installation finished`，且没有 `failed to hook`。

### 2. 检查 ColorX 能力位

```powershell
adb shell "cmd game ext gamecolorx getFeatures com.miHoYo.Yuanshen"
adb shell "logcat -d | grep 'getGamingFunctionCapability result' | tail -10"
```

预期 `getFeatures` 的 features 数组不再全零，能力位日志为非零（当前基线为 `1359`）。

### 3. 检查原神插帧实际开启

将原神游戏内帧率设为 **60fps**，启动游戏并进入游戏场景，然后尽快抓取：

```powershell
adb shell "logcat -d | grep -E 'FRC_TRACE|REPORT_OFRC_STATE|isSupportFrameInsertCosa|isSupportUniqueFrameInsertCosa|totalFrameInsertEnable|mOfrcAIStatus|EffectiveFpsDispatcher' | tail -40"
adb shell "dumpsys oplus_vrr_service | grep -E 'mIsGaming|CurPkgName|HighRefreshRate|PreferredFps'"
adb shell "dumpsys display | grep -E 'mActiveSfDisplayMode|renderFrameRate'"
```

预期看到：

```text
FRC_TRACE state pkg=com.miHoYo.Yuanshen enabled=true type=OFRC_AI_20 spec=60to120 reason=effective_open
GameSpaceUI.FrameInsertFeature: isSupportUniqueFrameInsertCosa, result: true
GameSpaceUI.FrameInsertFeature: ... totalFrameInsertEnable: true, frameInsertSpState: 1
gameoptHal: ... mOfrcAIStatus: 1, mTargetFps: 60, mFrameInsertStatus: 1
PreferredFps: 120.0
```

> `logcat` 是环形缓冲区，游戏启动数分钟后早期 `FRC_TRACE` 可能被覆盖；LSPosed 日志保存在 `/data/adb/lspd/log/`，更适合确认 Hook 安装情况。

## 使用提示与注意事项

- **游戏内保持 60fps**，系统会自动走 `60→120` 的 `OFRC_AI_20` 插帧；如果游戏内手动设为 120，插帧会按系统设计自动关闭，这是正常行为。
- 本模块 Hook 的是 `system_server` 中的 ColorOS 系统能力，且返回结果不区分调用包名。因此所有调用这些 Heimdall / ColorX 方法的系统组件都会看到被改写后的 root 判定结果，可能同时影响其他 ColorX / Coolex 能力，不只原神插帧。
- 实测能力位 `1359` 包含的不只 OFRC，不能保证“只影响原神插帧”。
- 本模块不用于绕过支付、金融、系统安全校验或全局 root 隐藏，请不要将其扩展到此类用途。
- 首次使用前建议确保了解 KernelSU / LSPosed 的救砖与回退方法；任何系统级模块都有一定风险。

## 构建

### 目录结构

```text
OnePlus15-OFRC-120FPS/
├─ .gitignore
├─ README.md
└─ ColorX_RootGuard_Fix/
   ├─ AndroidManifest.xml
   ├─ build.ps1
   ├─ README.md
   ├─ META-INF/xposed/
   │  ├─ module.prop
   │  ├─ scope.list
   │  └─ java_init.list
   ├─ res/values/strings.xml
   ├─ src/main/java/com/oneplus120fps/rootguardfix/ColorXRootGuardModule.java
   └─ tools/merge_apk.py
```

### 构建环境

`ColorX_RootGuard_Fix\build.ps1` 面向 Windows PowerShell，需要：

- JDK 17（脚本默认使用便携路径 `120fps_diagnostics\toolchain\jdk\jdk-17.0.21.1+2`）
- Android Build-Tools 35（`aapt2.exe`、`d8.bat`、`zipalign.exe`、`apksigner.bat`）
- Android 平台 35 的 `android.jar`
- `libxposed-api-102.0.0-classes.jar`（libxposed API 102）
- Python 3（用于 `tools\merge_apk.py`）

`build.ps1` 顶部默认从本地目录 `..\120fps_diagnostics\toolchain` 查找上述工具链：

```text
120fps_diagnostics/
└─ toolchain/
   ├─ jdk/jdk-17.0.21.1+2/
   ├─ build-tools/android-15/
   ├─ platform35/android-35/android.jar
   └─ libxposed-api-102.0.0-classes.jar
```

该目录仅用于本地构建，已在 `.gitignore` 中排除；可按自己的安装路径修改 `build.ps1` 顶部的 `$jdkHome`、`$buildTools`、`$androidJar`、`$xposedApiClasses`。

### 构建命令

```powershell
cd ColorX_RootGuard_Fix
.\build.ps1
```

构建脚本会依次执行 Java 编译、jar 打包、d8、aapt2、合并 `META-INF\xposed`、zipalign、签名与校验，输出：

```text
ColorX_RootGuard_Fix\dist\ColorX-RootGuard-Fix-v1.0.apk
```

首次构建且本地不存在 `signing\colorxfix.p12` 时，脚本会自动生成签名密钥；请妥善保存该密钥，不要提交到版本库。若已安装旧版本，请使用同一包名、同一签名进行覆盖升级。

## 系统更新（OTA）后

模块不修改 `/system`，而是每次 `system_server` 启动时通过反射按“类全名 + 方法名 + 参数签名”安装 Hook：

- 如果 OTA 后 root、LSPosed 和模块仍在，且新系统里 4 个目标类/方法/签名未变，通常**不需要重新编译或重装 APK**，重启后按“验证”一节复测即可。
- OTA 可能清除 root 或 LSPosed，或重置模块作用域；请先确认 root 和 LSPosed 是否正常。
- 如果最新 LSPosed 日志出现 `failed to hook`、Hook 不足 4 条，或能力位仍为 `0`：需要拉取新版 `/system/framework/oplus-services.jar` 反编译，重新定位对应类/方法并更新 `ColorXRootGuardModule.java`，然后重新构建、安装、重启验证。
- Android 大版本升级时，还需要检查 LSPosed 与 libxposed API 兼容性。

## 卸载与回退

任选其一：

1. 在 LSPosed 管理器中停用 **ColorX RootGuard Fix**，然后重启设备。
2. 卸载模块包后重启设备：

```powershell
adb uninstall com.oneplus120fps.rootguardfix
```

回退后 ColorOS 恢复原始 root 检测逻辑，原神插帧会回到失效状态，这是预期行为。不要通过停用游戏助手 / COSA、清空应用数据或修改系统分区来“绕过”。

## 免责声明

- 本项目按“现状”提供，不附带任何明示或默示担保；使用本模块导致的设备异常、数据丢失或系统功能变化由使用者自行承担。
- 本项目仅用于个人学习、研究及自有设备的兼容性调试；请遵守当地法律法规及你所用软件、系统的许可协议。
- 文中提及的 OnePlus、OPPO、ColorOS、原神等名称与商标归其各自权利人所有。
