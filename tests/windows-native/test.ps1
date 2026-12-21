$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$root = (Resolve-Path "$PSScriptRoot/../..").Path

& "$root/desktop/windows/build.ps1" -Tests
$native = Join-Path $root 'build/native'
$fixture = Join-Path $root ("build/native-tests-" + [guid]::NewGuid())

# Build a small Unicode fixture with an empty folder, a hidden file and data
# that must survive the ZIP round trip byte for byte.
New-Item -ItemType Directory -Path "$fixture/测试目录/空文件夹" -Force | Out-Null
[IO.File]::WriteAllText("$fixture/测试目录/中文.txt", "hello🌐")
[IO.File]::WriteAllBytes("$fixture/测试目录/随机.bin", [Security.Cryptography.RandomNumberGenerator]::GetBytes(400000))
[IO.File]::WriteAllText("$fixture/测试目录/hidden", "")
[IO.File]::SetAttributes("$fixture/测试目录/hidden", [IO.FileAttributes]::Hidden)

& "$native/native-tests.exe" $fixture

# The integration program is also the mock peer process used by the Go bridge
# interop tests; point both at the same fixture directory.
$env:TN_NATIVE_DIR = $fixture
$env:TN_NATIVE_TEST = Join-Path $native 'native-integration.exe'
try {
    $go = if ($env:GO) { $env:GO } else { 'go' }
    & $go -C "$root/tools/daemon" test -timeout 45s -count=1 -v ./bridge
} finally {
    $env:TN_NATIVE_TEST = $null
    $env:TN_NATIVE_DIR = $null
}

[IO.Compression.ZipFile]::ExtractToDirectory("$fixture/sample.zip", "$fixture/extracted")
foreach ($file in @('中文.txt', '随机.bin', 'hidden')) {
    $original = (Get-FileHash "$fixture/测试目录/$file").Hash
    $extracted = (Get-FileHash "$fixture/extracted/测试目录/$file").Hash
    if ($original -ne $extracted) {
        throw "Archive mismatch for $file"
    }
}
if (!(Test-Path "$fixture/extracted/测试目录/空文件夹")) {
    throw 'Missing empty folder'
}
Write-Host 'ZIP: PASS'

# Convert the rendered preview bitmaps to PNG for manual inspection.
Add-Type -AssemblyName System.Drawing
foreach ($path in Get-ChildItem -Path $fixture -Filter *.bmp) {
    $bitmap = [Drawing.Bitmap]::FromFile($path.FullName)
    try {
        $bitmap.Save([IO.Path]::ChangeExtension($path.FullName, 'png'), [Drawing.Imaging.ImageFormat]::Png)
    } finally {
        $bitmap.Dispose()
    }
}
Write-Host "Results in $fixture"
