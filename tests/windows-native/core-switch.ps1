# Offline only: shadow every service operation used by the installed adapter.
$ErrorActionPreference = 'Stop'
$adapter = Join-Path $PSScriptRoot '../../desktop/windows/update-service.ps1'
$base = [Environment]::GetFolderPath('ProgramFiles')
$global:tnMockEvents = [Collections.Generic.List[string]]::new()
$global:tnMockOfficial = [pscustomobject]@{DisplayName='Tailscale';PathName=(Join-Path $base 'Tailscale\tailscaled.exe');State='Stopped';StartMode='Auto'}
$global:tnMockPrivate = [pscustomobject]@{DisplayName='TailNova networking core';PathName=(Join-Path $base 'TailNova\core\tailscaled.exe');State='Running';StartMode='Auto'}
function Get-CimInstance($ClassName,$Filter) {
    if ($ClassName -ne 'Win32_Service') { throw 'unexpected probe' }
    switch -Exact ($Filter) {
        "Name='Tailscale'" { return $global:tnMockOfficial }
        "Name='TailNovaCore'" { return $global:tnMockPrivate }
        default { throw 'unexpected service' }
    }
}
function Start-Service($Name){$global:tnMockEvents.Add("start $Name")}
function Stop-Service($Name){$global:tnMockEvents.Add("stop $Name")}
function Get-Service($Name){
    $r=[pscustomobject]@{}
    $r | Add-Member ScriptMethod WaitForStatus {param($state,$timeout)}
    return $r
}
$v=(& $adapter SwitchPrivateStatus);if ($v -ne 'Running') {throw "private status: '$v'"}
if ((& $adapter SwitchOfficialStatus) -ne 'Stopped') {throw 'official status'}
& $adapter SwitchOfficialStart; & $adapter SwitchOfficialStop
if (($global:tnMockEvents -join ',') -ne 'start Tailscale,stop Tailscale') {throw 'wrong service selected'}
$global:tnMockOfficial.StartMode='Disabled'
if ((& $adapter SwitchOfficialStatus) -ne 'Disabled'){throw 'disabled status'}
$global:tnMockOfficial.PathName='C:\invalid-test-path\daemon.exe'
& $adapter SwitchOfficialStart 2>$null
if ($LASTEXITCODE -eq 0 -or $global:tnMockEvents.Count -ne 2){throw 'unverified service accepted'}
$global:tnMockOfficial=$null
if ((& $adapter SwitchOfficialStatus) -ne 'Absent'){throw 'missing status'}
Write-Output 'PASS Windows service handoff adapter (synthetic service objects only)'
