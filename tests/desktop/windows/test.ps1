# Safe suite. Run in PowerShell 7; the installer script fixtures run in the
# same Windows PowerShell host as setup. No installation or live account changes.
[CmdletBinding()]
param([switch]$SkipBuild, [switch]$FixturesOnly)

$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$root = (Resolve-Path "$PSScriptRoot/../../..").Path
$arch = if ($env:PROCESSOR_ARCHITECTURE -eq 'ARM64' -or $env:PROCESSOR_ARCHITEW6432 -eq 'ARM64') {'arm64'} else {'amd64'}
$native = Join-Path $root "build/windows-tests-$arch"
$go = if ($env:GO) {$env:GO} elseif (Get-Command go -ErrorAction SilentlyContinue) {'go'}
      else {Join-Path $root 'build/toolchain/go/bin/go.exe'}
$winPS = Join-Path $env:WINDIR 'System32/WindowsPowerShell/v1.0/powershell.exe'
$common = Join-Path $PSScriptRoot '../common/fixture.py'
. "$PSScriptRoot/paths.ps1"

# External commands, including child Windows PowerShell, must not silently fail.
function Run([string]$Exe, [string[]]$Arguments) {
    & $Exe @Arguments
    if ($LASTEXITCODE -ne 0) {throw "$Exe exited $LASTEXITCODE"}
}

# Never inherit opt-ins that address a real installation, daemon, unit or
# external fixture. Reintroduce only our own paths for the interop process.
$optIns = @('TN_TEST_INSTALLED_SCM','TAILNOVA_TEST_ARCHIVE',
    'TN_NETNS','TN_TEST_DIR','TN_NATIVE_TEST','TN_NATIVE_DIR','TN_NATIVE_FIXTURE')
$goEnvironment = @{ GOOS='windows'; GOARCH=$arch; GOWORK='off'; GOTOOLCHAIN='local'; GOFLAGS=''; CGO_ENABLED=$(if ($arch -eq 'amd64') {'1'} else {'0'}) }
$savedEnvironment = @{}
try {
    foreach ($name in $optIns) {
        $savedEnvironment[$name] = [Environment]::GetEnvironmentVariable($name,'Process')
        Remove-Item -LiteralPath "Env:$name" -ErrorAction SilentlyContinue
    }
    foreach ($name in $goEnvironment.Keys) {
        $savedEnvironment[$name] = [Environment]::GetEnvironmentVariable($name,'Process')
        [Environment]::SetEnvironmentVariable($name,$goEnvironment[$name],'Process')
    }
    foreach ($test in 'installer-service','install-transaction','registry-cleanup','install-locks','cli-path','start-shortcuts') {
        Run $winPS @('-NoProfile','-NonInteractive','-ExecutionPolicy','Bypass','-File',"$PSScriptRoot/$test.ps1")
    }
    Run python @("$PSScriptRoot/core-drive.py")
    if ($FixturesOnly) {
        Write-Host 'PASS Windows isolated fixtures'
        return
    }

    if (!$SkipBuild) { & "$root/desktop/windows/build.ps1" -Tests -Arch $arch }
    $version = (Get-Content "$root/android/module/module.prop" | Where-Object {$_ -match '^version='}).Substring(8)
    $metadata = (Get-Item -LiteralPath "$native/TailNova.exe").VersionInfo
    if ($metadata.FileVersion -ne "$version.0" -or $metadata.ProductVersion -ne "$version.0") {
        throw "TailNova PE version does not match module.prop"
    }
    Write-Host 'PASS PE application version'
    foreach ($image in 'flyout-test','tray-registration-test','start-pin-menu-test','native-tests','native-integration','desktop-transfer','drive-test') {
        if (!(Test-Path -LiteralPath "$native/$image.exe" -PathType Leaf)) {throw "Missing $image.exe; rebuild with -Tests"}
    }
    Run $go @('-C',"$root/desktop/updater",'test','-count=1','./...')

    # Only this run owns the newly generated fixture. Preserve it when any test
    # fails, and restore caller environment even if interop raises an exception.
    $base = Join-Path $root 'build/work/tests'
    [IO.Directory]::CreateDirectory($base) | Out-Null
    $base = (Resolve-Path -LiteralPath $base).Path
    $fixture = New-TestDirectory $base 'native-tests-'
    $passed = $false
    try {
        Run python @($common,'create',$fixture)
        Run "$native/flyout-test.exe" @()
        Run "$native/tray-registration-test.exe" @()
        Run "$native/start-pin-menu-test.exe" @('--signals')
        Run "$native/native-tests.exe" @($fixture)
        Run "$native/desktop-transfer.exe" @()
        Run "$native/drive-test.exe" @()

        $env:TN_NATIVE_DIR = $fixture
        $env:TN_NATIVE_TEST = Join-Path $native 'native-integration.exe'
        $race = @()
        if ($arch -eq 'amd64') {$race = @('-race')}
        Run $go (@('-C',"$root/tools/android/core",'test') + $race + @('-count=1','-timeout','45s','./bridge'))
        Run python @($common,'verify',$fixture)
        $passed = $true
    } finally {
        if (Test-Path -LiteralPath $fixture) {
            if ($passed) {
                Remove-TestDirectory $base $fixture 'native-tests-'
            } else {
                Write-Host "Fixture kept at $fixture"
            }
        }
    }
    Write-Host 'PASS Windows desktop'
} finally {
    foreach ($name in $savedEnvironment.Keys) {
        if ($null -eq $savedEnvironment[$name]) {
            Remove-Item -LiteralPath "Env:$name" -ErrorAction SilentlyContinue
        } else {
            [Environment]::SetEnvironmentVariable($name,$savedEnvironment[$name],'Process')
        }
    }
}
