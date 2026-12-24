$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$root = (Resolve-Path "$PSScriptRoot/../..").Path

$arch=if ($env:PROCESSOR_ARCHITECTURE -eq 'ARM64') {'arm64'} else {'amd64'}
& "$root/desktop/windows/build.ps1" -Tests -Arch $arch
$native=Join-Path $root $(if ($arch -eq 'arm64') {'build/native-arm64'} else {'build/native'})
$fixture = Join-Path $root ("build/work/tests/native-tests-" + [guid]::NewGuid().ToString('N'))
$keepFixture = $true

try {
    # Test the same Windows PowerShell host used by setup. The process, file and
    # registry tests use disposable paths; no network services or accounts change.
    foreach($test in 'installer-service','install-transaction','registry-cleanup','install-locks','cli-path','start-shortcuts') {
        & "$env:WINDIR/System32/WindowsPowerShell/v1.0/powershell.exe" -NoProfile -NonInteractive -ExecutionPolicy Bypass -File "$PSScriptRoot/$test.ps1"
    }
    python "$PSScriptRoot/core-handoff.py"
    $go = if ($env:GO) { $env:GO } else { 'go' }
    & $go -C "$root/desktop/updater" test -count=1 ./...
    # Build a small Unicode fixture with an empty folder, a hidden file and data
    # that must survive the ZIP round trip byte for byte.
    New-Item -ItemType Directory -Force -Path "$fixture/测试目录/空文件夹" | Out-Null
    [IO.File]::WriteAllText("$fixture/测试目录/中文.txt", "hello🌐")
    [IO.File]::WriteAllBytes("$fixture/测试目录/随机.bin", [Security.Cryptography.RandomNumberGenerator]::GetBytes(400000))
    [IO.File]::WriteAllText("$fixture/测试目录/hidden", "")
    [IO.File]::SetAttributes("$fixture/测试目录/hidden", [IO.FileAttributes]::Hidden)

    & "$native/flyout-test.exe"
    & "$native/tray-registration-test.exe"
    & "$native/native-tests.exe" $fixture
    & "$native/desktop-transfer.exe"

    # The integration program is also the mock peer process used by the Go bridge
    # interop tests; point both at the same fixture directory.
    $env:TN_NATIVE_DIR = $fixture
    $env:TN_NATIVE_TEST = Join-Path $native 'native-integration.exe'
    $race=@()
    if ($arch -eq "amd64") {$race=@("-race")}
    & $go -C "$root/tools/android/core" test @race -count=1 -timeout 45s ./bridge

    # Check the archive with an independent decoder from the one that wrote it.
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

    Remove-Item -LiteralPath $fixture -Recurse -Force
    $keepFixture = $false
    Write-Host 'PASS windows-native'
} finally {
    $env:TN_NATIVE_TEST = $null
    $env:TN_NATIVE_DIR = $null
    if ($keepFixture -and (Test-Path -LiteralPath $fixture)) {
        Write-Host "Fixture kept at $fixture"
    }
}
