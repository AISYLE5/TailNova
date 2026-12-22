$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$root = (Resolve-Path "$PSScriptRoot/../..").Path

$javaRoot = "$root/android/app/src/main/java/com/aisyle/tailnova"
$sdk = $env:ANDROID_SDK_ROOT ?? $env:ANDROID_HOME
$jar = "$root/build/android-34/android.jar"
if ($sdk) {
    $sdkJar = Join-Path $sdk 'platforms/android-34/android.jar'
    if (Test-Path -LiteralPath $sdkJar) {
        $jar = $sdkJar
    }
}

if (-not (Test-Path -LiteralPath $jar)) {
    throw 'Missing android-34/android.jar. Set ANDROID_SDK_ROOT or build the Android artifacts first.'
}

$out = Join-Path $root ("build/work/tests/clipboard-peer-" + [guid]::NewGuid().ToString('N'))
try {
    New-Item -ItemType Directory -Force -Path $out | Out-Null
    & javac -encoding UTF-8 --release 11 -cp $jar -d $out `
        "$javaRoot/Root.java" "$javaRoot/Api.java" `
        "$PSScriptRoot/PeerTest.java" `
        "$root/android/app/src/test/java/com/aisyle/tailnova/TestSupport.java"
    & java -cp "$out;$jar" com.aisyle.tailnova.PeerTest
} finally {
    if (Test-Path -LiteralPath $out) {
        Remove-Item -LiteralPath $out -Recurse -Force
    }
}
Write-Host 'PASS clipboard-peer'
