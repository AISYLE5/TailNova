$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$root = (Resolve-Path "$PSScriptRoot/../..").Path
& "$root/desktop/windows/Native/build.ps1" -Tests
$out = Join-Path $root ("build/native-tests-" + [guid]::NewGuid())
New-Item -ItemType Directory -Path "$out/测试目录/空文件夹" -Force | Out-Null
[IO.File]::WriteAllText("$out/测试目录/中文.txt", "hello🌐")
[IO.File]::WriteAllBytes("$out/测试目录/随机.bin", [Security.Cryptography.RandomNumberGenerator]::GetBytes(400000))
[IO.File]::WriteAllText("$out/测试目录/hidden", "")
[IO.File]::SetAttributes("$out/测试目录/hidden", [IO.FileAttributes]::Hidden)
& "$root/build/native/native-tests.exe" $out
$env:TN_NATIVE_DIR = $out
$env:TN_NATIVE_TEST = "$root/build/native/native-integration.exe"
try {
    $go = if (Test-Path "$root/build/go-sdk/go/bin/go.exe") { "$root/build/go-sdk/go/bin/go.exe" } else { 'go' }
    & $go -C "$root/tools/daemon" test -timeout 45s -count=1 -v ./bridge
} finally { $env:TN_NATIVE_TEST = $null; $env:TN_NATIVE_DIR = $null }
[IO.Compression.ZipFile]::ExtractToDirectory("$out/sample.zip","$out/extracted")
foreach ($file in @('中文.txt','随机.bin','hidden')) {
    if ((Get-FileHash "$out/测试目录/$file").Hash -ne (Get-FileHash "$out/extracted/测试目录/$file").Hash) {
        throw "Archive mismatch for $file"
    }
}
if (!(Test-Path "$out/extracted/测试目录/空文件夹")) { throw 'Missing empty folder' }
Write-Host "ZIP: PASS"
Add-Type -AssemblyName System.Drawing
foreach ($path in Get-ChildItem -Path $out -Filter *.bmp) {
    $bitmap = [Drawing.Bitmap]::FromFile($path.FullName)
    try { $bitmap.Save([IO.Path]::ChangeExtension($path.FullName,'png'), [Drawing.Imaging.ImageFormat]::Png) }
    finally { $bitmap.Dispose() }
}
Write-Host "Results in $out"
