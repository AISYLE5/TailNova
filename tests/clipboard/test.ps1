$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$root = (Resolve-Path "$PSScriptRoot/../..").Path

# Runs the native clipboard, queue and Go bridge interop tests first.
& "$PSScriptRoot/../windows-native/test.ps1"

$javaRoot = "$root/android/app/src/main/java/com/aisyle/tailnova"
$out = Join-Path $root ("build/interop-" + [guid]::NewGuid())
New-Item -ItemType Directory -Path $out | Out-Null

$sdk = $env:ANDROID_SDK_ROOT ?? $env:ANDROID_HOME
$jar = "$root/build/android-34/android.jar"
if ($sdk) {
    $sdkJar = Join-Path $sdk 'platforms/android-34/android.jar'
    if (Test-Path -LiteralPath $sdkJar) {
        $jar = $sdkJar
    }
}

if (-not (Test-Path -LiteralPath $jar)) {
    Write-Warning 'Android peer test skipped. Set ANDROID_SDK_ROOT to an SDK with platform 34.'
    exit 0
}

& javac -encoding UTF-8 --release 11 -cp $jar -d $out `
    "$javaRoot/Root.java" "$javaRoot/Api.java" "$PSScriptRoot/PeerTest.java"
& java -cp "$out;$jar" com.aisyle.tailnova.PeerTest
