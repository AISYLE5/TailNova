$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$root = (Resolve-Path "$PSScriptRoot/../..").Path
$out = Join-Path $root ("build/interop-" + [guid]::NewGuid())
New-Item -ItemType Directory -Path $out | Out-Null
& "$PSScriptRoot/../windows-native/test.ps1"

$src = "$root/android/app/src/main/java/com/paras/tailbridge"
$sdk = $env:ANDROID_SDK_ROOT ?? $env:ANDROID_HOME
$jar = "$root/build/android-34/android.jar"
if ($sdk -and (Test-Path "$sdk/platforms/android-34/android.jar")) {
    $jar = "$sdk/platforms/android-34/android.jar"
}
if (Test-Path $jar) {
    javac -encoding UTF-8 --release 11 -cp $jar -d $out "$src/Root.java" "$src/Api.java" "$PSScriptRoot/PeerTest.java"
    java -cp "$out;$jar" com.paras.tailbridge.PeerTest
} else {
    Write-Warning 'Android peer test skipped. Set ANDROID_SDK_ROOT to an SDK with platform 34.'
}
