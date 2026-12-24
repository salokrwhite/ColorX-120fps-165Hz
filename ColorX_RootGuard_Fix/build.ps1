param(
    [switch]$SkipSigningKeyGeneration
)

$ErrorActionPreference = "Stop"

$projectRoot = $PSScriptRoot
$workspaceRoot = Split-Path -Parent $projectRoot
$toolchainRoot = Join-Path $workspaceRoot "120fps_diagnostics\toolchain"

$jdkHome = Join-Path $toolchainRoot "jdk\jdk-17.0.21.1+2"
$jdkBin = Join-Path $jdkHome "bin"
$buildTools = Join-Path $toolchainRoot "build-tools\android-15"
$androidJar = Join-Path $toolchainRoot "platform35\android-35\android.jar"
$xposedApiClasses = Join-Path $toolchainRoot "libxposed-api-102.0.0-classes.jar"

$env:JAVA_HOME = $jdkHome
$env:Path = "$jdkBin;$env:Path"

$buildDir = Join-Path $projectRoot "build"
$classesDir = Join-Path $buildDir "classes"
$dexDir = Join-Path $buildDir "dex"
$distDir = Join-Path $projectRoot "dist"
$signingDir = Join-Path $projectRoot "signing"

foreach ($dir in @($buildDir, $classesDir, $dexDir, $distDir, $signingDir)) {
    New-Item -ItemType Directory -Force -Path $dir | Out-Null
}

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
& python (Join-Path $projectRoot "tools\merge_apk.py") `
    $baseApk `
    (Join-Path $dexDir "classes.dex") `
    (Join-Path $projectRoot "META-INF\xposed") `
    $mergedApk
if ($LASTEXITCODE -ne 0) {
    throw "merge_apk.py failed with exit code $LASTEXITCODE"
}

$alignedApk = Join-Path $buildDir "aligned-unsigned.apk"
& (Join-Path $buildTools "zipalign.exe") -f -p 4 $mergedApk $alignedApk
if ($LASTEXITCODE -ne 0) {
    throw "zipalign failed with exit code $LASTEXITCODE"
}

$keystore = Join-Path $signingDir "colorxfix.p12"
if (-not (Test-Path -LiteralPath $keystore)) {
    if ($SkipSigningKeyGeneration) {
        throw "Signing keystore does not exist and key generation was skipped"
    }

    & (Join-Path $jdkBin "keytool.exe") `
        -genkeypair `
        -keystore $keystore `
        -storetype PKCS12 `
        -alias colorxfix `
        -keyalg RSA `
        -keysize 2048 `
        -validity 10000 `
        -storepass android `
        -keypass android `
        -dname "CN=ColorX RootGuard Fix,O=Local,C=CN"
    if ($LASTEXITCODE -ne 0) {
        throw "keytool failed with exit code $LASTEXITCODE"
    }
}

$signedApk = Join-Path $distDir "ColorX-RootGuard-Fix-v1.0.apk"
& (Join-Path $buildTools "apksigner.bat") sign `
    --ks $keystore `
    --ks-key-alias colorxfix `
    --ks-pass pass:android `
    --key-pass pass:android `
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
