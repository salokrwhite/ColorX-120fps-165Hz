param(
    [switch]$SkipSigningKeyGeneration,
    [string]$ToolchainRoot,
    [string]$JdkHome,
    [string]$BuildTools,
    [string]$AndroidJar,
    [string]$XposedApiClasses,
    [string]$ZigExe,
    [string]$Keystore,
    [string]$KeystorePass,
    [string]$KeyAlias,
    [string]$KeyPass,
    [switch]$NoDownload
)

$ErrorActionPreference = "Stop"

try { Add-Type -AssemblyName System.IO.Compression -ErrorAction Stop } catch { }
try { Add-Type -AssemblyName System.IO.Compression.FileSystem -ErrorAction Stop } catch { }

$projectRoot = $PSScriptRoot
$workspaceRoot = Split-Path -Parent $projectRoot

function Resolve-ToolchainRoot {
    if ($ToolchainRoot) {
        if (-not (Test-Path -LiteralPath $ToolchainRoot)) {
            throw "ToolchainRoot not found: $ToolchainRoot"
        }
        return (Resolve-Path -LiteralPath $ToolchainRoot).Path
    }
    if ($env:COLORX_TOOLCHAIN_ROOT -and (Test-Path -LiteralPath $env:COLORX_TOOLCHAIN_ROOT)) {
        return (Resolve-Path -LiteralPath $env:COLORX_TOOLCHAIN_ROOT).Path
    }
    $default = Join-Path $workspaceRoot "120fps_diagnostics\toolchain"
    if (Test-Path -LiteralPath $default) {
        return (Resolve-Path -LiteralPath $default).Path
    }
    return $null
}

function Resolve-JdkHome {
    $candidates = @()
    if ($JdkHome) {
        if (-not (Test-Path -LiteralPath (Join-Path $JdkHome "bin\javac.exe"))) {
            throw "JdkHome does not contain bin\javac.exe: $JdkHome"
        }
        return (Resolve-Path -LiteralPath $JdkHome).Path
    }
    if ($env:JAVA_HOME) { $candidates += $env:JAVA_HOME }
    if ($toolchainRoot) {
        $jdkParent = Join-Path $toolchainRoot "jdk"
        if (Test-Path -LiteralPath $jdkParent) {
            $candidates += Get-ChildItem -LiteralPath $jdkParent -Directory |
                Sort-Object Name -Descending |
                ForEach-Object { $_.FullName }
        }
    }
    foreach ($candidate in $candidates) {
        if ($candidate -and (Test-Path -LiteralPath (Join-Path $candidate "bin\javac.exe"))) {
            return (Resolve-Path -LiteralPath $candidate).Path
        }
    }
    $javac = Get-Command javac.exe -ErrorAction SilentlyContinue
    if ($javac) {
        $candidate = Split-Path -Parent (Split-Path -Parent $javac.Source)
        if (Test-Path -LiteralPath (Join-Path $candidate "bin\javac.exe")) {
            return (Resolve-Path -LiteralPath $candidate).Path
        }
    }
    throw "JDK not found. Install JDK 17 and set JAVA_HOME, or pass -JdkHome <path>, or pass -ToolchainRoot <path>."
}

function Test-BuildToolsDir([string]$dir) {
    if (-not $dir -or -not (Test-Path -LiteralPath $dir)) { return $false }
    foreach ($tool in @("aapt2.exe", "d8.bat", "zipalign.exe", "apksigner.bat")) {
        if (-not (Test-Path -LiteralPath (Join-Path $dir $tool))) { return $false }
    }
    return $true
}

function Resolve-BuildTools {
    if ($BuildTools) {
        if (-not (Test-BuildToolsDir $BuildTools)) {
            throw "BuildTools is missing aapt2.exe/d8.bat/zipalign.exe/apksigner.bat: $BuildTools"
        }
        return (Resolve-Path -LiteralPath $BuildTools).Path
    }
    $candidates = @()
    if ($env:ANDROID_BUILD_TOOLS) { $candidates += $env:ANDROID_BUILD_TOOLS }
    if ($toolchainRoot) {
        $btParent = Join-Path $toolchainRoot "build-tools"
        if (Test-Path -LiteralPath $btParent) {
            $preferred = Join-Path $btParent "android-15"
            if (Test-BuildToolsDir $preferred) { return (Resolve-Path -LiteralPath $preferred).Path }
            $candidates += Get-ChildItem -LiteralPath $btParent -Directory |
                Sort-Object Name -Descending |
                ForEach-Object { $_.FullName }
        }
    }
    $sdkRoots = @()
    if ($env:ANDROID_HOME) { $sdkRoots += $env:ANDROID_HOME }
    if ($env:ANDROID_SDK_ROOT) { $sdkRoots += $env:ANDROID_SDK_ROOT }
    if ($env:LOCALAPPDATA) { $sdkRoots += (Join-Path $env:LOCALAPPDATA "Android\Sdk") }
    foreach ($sdk in $sdkRoots) {
        if (-not $sdk) { continue }
        $btParent = Join-Path $sdk "build-tools"
        if (Test-Path -LiteralPath $btParent) {
            $candidates += Get-ChildItem -LiteralPath $btParent -Directory |
                Sort-Object Name -Descending |
                ForEach-Object { $_.FullName }
        }
    }
    foreach ($candidate in $candidates) {
        if (Test-BuildToolsDir $candidate) {
            return (Resolve-Path -LiteralPath $candidate).Path
        }
    }
    $aapt2 = Get-Command aapt2.exe -ErrorAction SilentlyContinue
    if ($aapt2) {
        $candidate = Split-Path -Parent $aapt2.Source
        if (Test-BuildToolsDir $candidate) { return $candidate }
    }
    throw "Android build-tools 35 not found. Set ANDROID_HOME/ANDROID_SDK_ROOT, or pass -BuildTools <path>, or pass -ToolchainRoot <path>."
}

function Resolve-AndroidJar {
    if ($AndroidJar) {
        if (-not (Test-Path -LiteralPath $AndroidJar)) {
            throw "AndroidJar not found: $AndroidJar"
        }
        return (Resolve-Path -LiteralPath $AndroidJar).Path
    }
    $candidates = @()
    if ($toolchainRoot) {
        $candidates += (Join-Path $toolchainRoot "platform35\android-35\android.jar")
    }
    $sdkRoots = @()
    if ($env:ANDROID_HOME) { $sdkRoots += $env:ANDROID_HOME }
    if ($env:ANDROID_SDK_ROOT) { $sdkRoots += $env:ANDROID_SDK_ROOT }
    if ($env:LOCALAPPDATA) { $sdkRoots += (Join-Path $env:LOCALAPPDATA "Android\Sdk") }
    foreach ($sdk in $sdkRoots) {
        if (-not $sdk) { continue }
        $platformsDir = Join-Path $sdk "platforms"
        if (Test-Path -LiteralPath $platformsDir) {
            $candidates += (Join-Path $platformsDir "android-35\android.jar")
            $candidates += Get-ChildItem -LiteralPath $platformsDir -Directory |
                Sort-Object Name -Descending |
                ForEach-Object { Join-Path $_.FullName "android.jar" }
        }
    }
    foreach ($candidate in $candidates) {
        if ($candidate -and (Test-Path -LiteralPath $candidate)) {
            return (Resolve-Path -LiteralPath $candidate).Path
        }
    }
    throw "Android platform android-35 android.jar not found. Set ANDROID_HOME/ANDROID_SDK_ROOT, or pass -AndroidJar <path>, or pass -ToolchainRoot <path>."
}

function Resolve-XposedApiClasses {
    if ($XposedApiClasses) {
        if (-not (Test-Path -LiteralPath $XposedApiClasses)) {
            throw "XposedApiClasses not found: $XposedApiClasses"
        }
        return (Resolve-Path -LiteralPath $XposedApiClasses).Path
    }
    $candidates = @()
    if ($toolchainRoot) {
        $candidates += (Join-Path $toolchainRoot "libxposed-api-102.0.0-classes.jar")
    }
    if ($env:XPOSED_API_CLASSES) { $candidates += $env:XPOSED_API_CLASSES }
    $candidates += (Join-Path $projectRoot "libs\libxposed-api-102.0.0-classes.jar")
    foreach ($candidate in $candidates) {
        if ($candidate -and (Test-Path -LiteralPath $candidate)) {
            return (Resolve-Path -LiteralPath $candidate).Path
        }
    }
    $cachedJar = Join-Path $buildDir "libxposed-api-102.0.0-classes.jar"
    if (Test-Path -LiteralPath $cachedJar) { return $cachedJar }
    if ($NoDownload) {
        throw "libxposed API 102 jar not found and -NoDownload was specified. Download api-102.0.0.aar from Maven Central and pass -XposedApiClasses <classes.jar>."
    }
    $aar = Join-Path $buildDir "libxposed-api-102.0.0.aar"
    $url = "https://repo1.maven.org/maven2/io/github/libxposed/api/102.0.0/api-102.0.0.aar"
    Write-Host "libxposed API 102 not found locally; downloading $url"
    try {
        Invoke-WebRequest -Uri $url -OutFile $aar -UseBasicParsing -TimeoutSec 60
    } catch {
        throw "Failed to download libxposed API 102 from ${url}: $($_.Exception.Message). Download it manually and pass -XposedApiClasses <classes.jar>."
    }
    $aarZip = [System.IO.Compression.ZipFile]::OpenRead($aar)
    try {
        $entry = $aarZip.GetEntry("classes.jar")
        if (-not $entry) { throw "classes.jar not found inside $aar" }
        $inputStream = $entry.Open()
        try {
            $outputStream = [System.IO.File]::Create($cachedJar)
            try { $inputStream.CopyTo($outputStream) } finally { $outputStream.Dispose() }
        } finally { $inputStream.Dispose() }
    } finally {
        $aarZip.Dispose()
    }
    return $cachedJar
}

function Resolve-ZigExe {
    if ($ZigExe) {
        if (-not (Test-Path -LiteralPath $ZigExe)) {
            throw "ZigExe not found: $ZigExe"
        }
        return (Resolve-Path -LiteralPath $ZigExe).Path
    }
    $candidates = @()
    if ($env:COLORX_ZIG_EXE) { $candidates += $env:COLORX_ZIG_EXE }
    if ($toolchainRoot) {
        $candidates += (Join-Path $toolchainRoot "zig\zig.exe")
        $zigParent = Join-Path $toolchainRoot "zig"
        if (Test-Path -LiteralPath $zigParent) {
            $candidates += Get-ChildItem -LiteralPath $zigParent -Recurse -Filter "zig.exe" -File |
                ForEach-Object { $_.FullName }
        }
    }
    $candidates += "D:\QQDownload\Data\yuanshen\_analysis\zig\zig-windows-x86_64-0.13.0\zig.exe"
    $zigCommand = Get-Command zig.exe -ErrorAction SilentlyContinue
    if ($zigCommand) { $candidates += $zigCommand.Source }
    foreach ($candidate in $candidates) {
        if ($candidate -and (Test-Path -LiteralPath $candidate)) {
            return (Resolve-Path -LiteralPath $candidate).Path
        }
    }
    throw "Zig not found. Pass -ZigExe <path>, set COLORX_ZIG_EXE, or put zig.exe on PATH."
}

function Merge-Apk([string]$BaseApk, [string]$DexFile, [string]$MetaDir,
                   [string]$NativeSo, [string]$OutputApk) {
    Copy-Item -LiteralPath $BaseApk -Destination $OutputApk -Force
    $zip = [System.IO.Compression.ZipFile]::Open($OutputApk, [System.IO.Compression.ZipArchiveMode]::Update)
    try {
        $dexEntry = $zip.CreateEntry("classes.dex", [System.IO.Compression.CompressionLevel]::NoCompression)
        $inputStream = [System.IO.File]::OpenRead($DexFile)
        try {
            $outputStream = $dexEntry.Open()
            try { $inputStream.CopyTo($outputStream) } finally { $outputStream.Dispose() }
        } finally { $inputStream.Dispose() }
        if ($NativeSo) {
            if (-not (Test-Path -LiteralPath $NativeSo)) {
                throw "Native library not found: $NativeSo"
            }
            $nativeEntry = $zip.CreateEntry(
                "lib/arm64-v8a/libgpuopt.so",
                [System.IO.Compression.CompressionLevel]::NoCompression)
            $inputStream = [System.IO.File]::OpenRead($NativeSo)
            try {
                $outputStream = $nativeEntry.Open()
                try { $inputStream.CopyTo($outputStream) } finally { $outputStream.Dispose() }
            } finally { $inputStream.Dispose() }
        }
        $resolvedMetaDir = (Resolve-Path -LiteralPath $MetaDir).Path.TrimEnd('\', '/')
        foreach ($file in Get-ChildItem -LiteralPath $resolvedMetaDir -Recurse -File | Sort-Object FullName) {
            $relativePath = $file.FullName.Substring($resolvedMetaDir.Length).TrimStart('\', '/').Replace('\', '/')
            $entry = $zip.CreateEntry("META-INF/xposed/$relativePath", [System.IO.Compression.CompressionLevel]::Optimal)
            $inputStream = [System.IO.File]::OpenRead($file.FullName)
            try {
                $outputStream = $entry.Open()
                try { $inputStream.CopyTo($outputStream) } finally { $outputStream.Dispose() }
            } finally { $inputStream.Dispose() }
        }
    } finally {
        $zip.Dispose()
    }
}

$toolchainRoot = Resolve-ToolchainRoot
$jdkHome = Resolve-JdkHome
$jdkBin = Join-Path $jdkHome "bin"
$buildTools = Resolve-BuildTools
$androidJar = Resolve-AndroidJar
$env:JAVA_HOME = $jdkHome
$env:Path = "$jdkBin;$env:Path"

$buildDir = Join-Path $projectRoot "build"
$classesDir = Join-Path $buildDir "classes"
$dexDir = Join-Path $buildDir "dex"
$nativeDir = Join-Path $buildDir "native"
$distDir = Join-Path $projectRoot "dist"
$signingDir = Join-Path $projectRoot "signing"

foreach ($dir in @($buildDir, $classesDir, $dexDir, $nativeDir, $distDir, $signingDir)) {
    New-Item -ItemType Directory -Force -Path $dir | Out-Null
}

$xposedApiClasses = Resolve-XposedApiClasses
$zigExecutable = Resolve-ZigExe
$manifestPath = Join-Path $projectRoot "AndroidManifest.xml"
$manifestText = Get-Content -LiteralPath $manifestPath -Raw
$versionMatch = [regex]::Match($manifestText, 'android:versionName\s*=\s*"([^"]+)"')
if (-not $versionMatch.Success) { throw "android:versionName not found in $manifestPath" }
$versionName = $versionMatch.Groups[1].Value

Write-Output "JDK: $jdkHome"
Write-Output "Build tools: $buildTools"
Write-Output "Android platform jar: $androidJar"
Write-Output "libxposed API: $xposedApiClasses"
Write-Output "Zig: $zigExecutable"
Write-Output "Keystore: $(if ($Keystore) { $Keystore } elseif ($env:COLORX_KEYSTORE) { $env:COLORX_KEYSTORE } else { Join-Path $signingDir 'colorxfix.p12' })"

Get-ChildItem -LiteralPath $classesDir -Recurse -File -ErrorAction SilentlyContinue |
    Remove-Item -Force
Get-ChildItem -LiteralPath $dexDir -Recurse -File -ErrorAction SilentlyContinue |
    Remove-Item -Force

$sources = Get-ChildItem -LiteralPath (Join-Path $projectRoot "src") -Recurse -Filter "*.java" |
    ForEach-Object { $_.FullName }

& (Join-Path $jdkBin "javac.exe") `
    --release 8 `
    -encoding UTF-8 `
    -cp "$xposedApiClasses;$androidJar" `
    -d $classesDir `
    $sources
if ($LASTEXITCODE -ne 0) {
    throw "javac failed with exit code $LASTEXITCODE"
}

$classesJar = Join-Path $buildDir "module-classes.jar"
& (Join-Path $jdkBin "jar.exe") cf $classesJar -C $classesDir .
if ($LASTEXITCODE -ne 0) {
    throw "jar failed with exit code $LASTEXITCODE"
}

& (Join-Path $buildTools "d8.bat") `
    --release `
    --min-api 31 `
    --lib $androidJar `
    --classpath $xposedApiClasses `
    --output $dexDir `
    $classesJar
if ($LASTEXITCODE -ne 0) {
    throw "d8 failed with exit code $LASTEXITCODE"
}

$nativeStubDir = Join-Path $nativeDir "stubs"
New-Item -ItemType Directory -Force -Path $nativeStubDir | Out-Null
$logStub = Join-Path $nativeStubDir "liblog.so"
& $zigExecutable cc `
    -target aarch64-linux-musl `
    -shared `
    -fPIC `
    -O2 `
    -s `
    "-Wl,-soname,liblog.so" `
    -o $logStub `
    (Join-Path $projectRoot "src\main\cpp\log_stub.c")
if ($LASTEXITCODE -ne 0) {
    throw "native log stub build failed with exit code $LASTEXITCODE"
}

$dlStub = Join-Path $nativeStubDir "libdl.so"
& $zigExecutable cc `
    -target aarch64-linux-musl `
    -shared `
    -fPIC `
    -O2 `
    -s `
    "-Wl,-soname,libdl.so" `
    -o $dlStub `
    (Join-Path $projectRoot "src\main\cpp\dl_stub.c")
if ($LASTEXITCODE -ne 0) {
    throw "native dl stub build failed with exit code $LASTEXITCODE"
}

$nativeSo = Join-Path $nativeDir "libgpuopt.so"
& $zigExecutable cc `
    -target aarch64-linux-musl `
    -shared `
    -fPIC `
    -O2 `
    "-Wl,-soname,libgpuopt.so" `
    "-Wl,--no-as-needed" `
    "-L$nativeStubDir" `
    -llog `
    $dlStub `
    -o $nativeSo `
    (Join-Path $projectRoot "src\main\cpp\gpuopt.c")
if ($LASTEXITCODE -ne 0) {
    throw "native gpuopt build failed with exit code $LASTEXITCODE"
}

$compiledRes = Join-Path $buildDir "compiled-res.zip"
& (Join-Path $buildTools "aapt2.exe") compile `
    --dir (Join-Path $projectRoot "res") `
    -o $compiledRes
if ($LASTEXITCODE -ne 0) {
    throw "aapt2 compile failed with exit code $LASTEXITCODE"
}

$baseApk = Join-Path $buildDir "base-unsigned.apk"
& (Join-Path $buildTools "aapt2.exe") link `
    -o $baseApk `
    -I $androidJar `
    --manifest (Join-Path $projectRoot "AndroidManifest.xml") `
    -R $compiledRes `
    --auto-add-overlay
if ($LASTEXITCODE -ne 0) {
    throw "aapt2 link failed with exit code $LASTEXITCODE"
}

$mergedApk = Join-Path $buildDir "merged-unsigned.apk"
Merge-Apk $baseApk (Join-Path $dexDir "classes.dex") (Join-Path $projectRoot "META-INF\xposed") $nativeSo $mergedApk

$alignedApk = Join-Path $buildDir "aligned-unsigned.apk"
& (Join-Path $buildTools "zipalign.exe") -f -p 4 $mergedApk $alignedApk
if ($LASTEXITCODE -ne 0) {
    throw "zipalign failed with exit code $LASTEXITCODE"
}

if (-not $Keystore) {
    if ($env:COLORX_KEYSTORE) {
        $Keystore = $env:COLORX_KEYSTORE
    } else {
        $Keystore = Join-Path $signingDir "colorxfix.p12"
    }
}
if (-not $KeystorePass) {
    if ($env:COLORX_KEYSTORE_PASS) { $KeystorePass = $env:COLORX_KEYSTORE_PASS } else { $KeystorePass = "android" }
}
if (-not $KeyAlias) {
    if ($env:COLORX_KEY_ALIAS) { $KeyAlias = $env:COLORX_KEY_ALIAS } else { $KeyAlias = "colorxfix" }
}
if (-not $KeyPass) {
    if ($env:COLORX_KEY_PASS) { $KeyPass = $env:COLORX_KEY_PASS } else { $KeyPass = $KeystorePass }
}

if (-not (Test-Path -LiteralPath $Keystore)) {
    if ($SkipSigningKeyGeneration) {
        throw "Signing keystore does not exist and key generation was skipped"
    }

    Write-Output "Signing keystore not found; generating a new local key at $Keystore"
    & (Join-Path $jdkBin "keytool.exe") `
        -genkeypair `
        -keystore $Keystore `
        -storetype PKCS12 `
        -alias $KeyAlias `
        -keyalg RSA `
        -keysize 2048 `
        -validity 10000 `
        -storepass $KeystorePass `
        -keypass $KeyPass `
        -dname "CN=ColorX 120fps 165Hz,O=Local,C=CN"
    if ($LASTEXITCODE -ne 0) {
        throw "keytool failed with exit code $LASTEXITCODE"
    }
}

$signedApk = Join-Path $distDir "ColorX-120fps-165Hz-v$versionName.apk"
& (Join-Path $buildTools "apksigner.bat") sign `
    --ks $Keystore `
    --ks-key-alias $KeyAlias `
    --ks-pass "pass:$KeystorePass" `
    --key-pass "pass:$KeyPass" `
    --out $signedApk `
    $alignedApk
if ($LASTEXITCODE -ne 0) {
    throw "apksigner sign failed with exit code $LASTEXITCODE"
}

& (Join-Path $buildTools "apksigner.bat") verify --verbose --print-certs $signedApk
if ($LASTEXITCODE -ne 0) {
    throw "apksigner verify failed with exit code $LASTEXITCODE"
}

Write-Output "Built: $signedApk"
