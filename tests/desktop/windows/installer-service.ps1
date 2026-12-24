# Exercise the real switch logic with in-memory SCM and registry adapters.
# No system service, networking, process or registry change occurs.
$ErrorActionPreference='Stop'
. "$PSScriptRoot\..\..\..\desktop\windows\core-service.ps1"
$pf=[Environment]::GetFolderPath('ProgramFiles')
$ourImage=Join-Path $pf 'TailNova\core\tailscaled.exe'
$officialImage=Join-Path $pf 'Tailscale\tailscaled.exe'
function Same($a,$b) { if ([string]$a -cne [string]$b) {throw "Expected '$b', got '$a'"} }
function Reset-Fixture {
    $script:services=@{};$script:prior=$null;$script:marker=$false
    $script:failApi=$false;$script:api=0;$script:starts=@()
}
function Fixture($Name,$Image,$Title,$Status,$Mode) {
    $services[$Name]=[pscustomobject]@{Name=$Name; DisplayName=$Title; PathName=('"'+$Image+'"');State=$Status;StartMode=$Mode}
}
function Read-Scm($Name) { $services[$Name] }
function Restore-Official($Root) {}
function Get-Process {return $null}
function Stop-TailNovaClients($r) {}
function Test-ReplaceablePayload($r) {if($script:lockFixture){throw 'TN_BUSY'}}
function Test-Path {param($LiteralPath,$PathType); return $LiteralPath -eq $ourImage}
function Set-Service {param($Name,$StartupType);Same $Name 'TailNovaCore';$services[$Name].StartMode=if($StartupType -eq "Automatic"){"Auto"}else{$StartupType}}
function Stop-Scm($Service) {Same $Service.Name 'TailNovaCore';$Service.State='Stopped'}
function Start-Service {param($Name,$ErrorAction);Same $Name 'TailNovaCore';$services[$Name].State='Running';$script:starts+=@($Name)}
function New-Service {param($Name,$BinaryPathName,$DisplayName,$StartupType); Same $Name 'TailNovaCore';Same $BinaryPathName ('"'+$ourImage+'"');Fixture $Name $ourImage $DisplayName 'Stopped' $(if($StartupType -eq 'Automatic'){'Auto'}else{$StartupType})}
function Get-Service {param($Name);$o=[pscustomobject]@{};$o| Add-Member ScriptMethod WaitForStatus {param($state,$timeout)};$o}
function Delete-Scm($Name) { $services.Remove($Name) }
function Wait-CoreApi($Binary) {Same $Binary $ourImage;$script:api++;if ($script:failApi) {throw 'fixture not ready'};return 'Owned'}

Reset-Fixture
Same (Invoke-TailNovaCore Probe) 'Absent'
Same (Invoke-TailNovaCore Start) 'Owned'
Same $services.TailNovaCore.State 'Running'
Same $api 1
Same (Invoke-TailNovaCore Remove) 'Removed'
Same $services.Count 0

# Official installed and enabled, even if stopped, is the selected core.
# Never activate the private service alongside an enabled official service.
foreach ($state in 'Running','Stopped') {foreach ($mode in 'Auto','Manual','Disabled') {
    Reset-Fixture
    Fixture Tailscale $officialImage Tailscale $state $mode
    $official=($state -eq 'Running' -or $mode -ne 'Disabled')
    $backend=if($state -eq 'Running'){'Official'}elseif($official){'OfficialStopped'}else{'Owned'}
    Same (Invoke-TailNovaCore Probe) $(if($official){"Official$state"}else{'Absent'})
    foreach($attempt in 1,2) {
        Same (Invoke-TailNovaCore Prepare) 'Prepared'
        Same (Invoke-TailNovaCore Start) $backend
        Same $services.Tailscale.State $state
        Same $services.Tailscale.StartMode $mode
        Same $services.TailNovaCore.State $(if($official){'Stopped'}else{'Running'})
        Same $services.TailNovaCore.StartMode $(if($official){'Disabled'}else{'Auto'})
    }
    Same $api $(if($official){0}else{2})
    Same (Invoke-TailNovaCore Remove) 'Removed'
    Same $services.Tailscale.State $state; Same $services.Tailscale.StartMode $mode
    Same $services.Count 1
}}
Reset-Fixture
$script:failApi=$true
try {Invoke-TailNovaCore Start;throw 'expected rollback'} catch {Same $_.Exception.Message 'fixture not ready'}
Same $services.Count 0
# A foreign SCM record is never adopted, even when its image matches ours.
Reset-Fixture
Fixture Tailscale $ourImage 'TailNova networking core' Running Auto
Same (Invoke-TailNovaCore Probe) 'Unknown'
foreach ($op in 'Prepare','Start') {
    try {Invoke-TailNovaCore $op;throw 'expected refusal'} catch {Same $_.Exception.Message 'TN_OTHER'}
}
Same (Invoke-TailNovaCore Remove) 'Removed'
Same $services.Tailscale.State 'Running';Same $services.Tailscale.StartMode 'Auto'
foreach ($name in 'TailNovaCore','Tailscale') {
    Reset-Fixture;Fixture $name 'C:\Other\service.exe' 'Different' Running Auto
    Same (Invoke-TailNovaCore Probe) 'Unknown'
    try {Invoke-TailNovaCore Start;throw 'expected refusal'} catch {Same $_.Exception.Message 'TN_OTHER'}
    Same $services[$name].State 'Running';Same $api 0
}
# Preflight must restore a running private service if a third party still holds
# the payload, both on reinstall and uninstall, without touching the official service.
foreach($operationUnderTest in 'Prepare','Remove') {
    Reset-Fixture; Fixture TailNovaCore $ourImage 'TailNova networking core' Running Auto
    Fixture Tailscale $officialImage Tailscale Stopped Disabled
    $script:lockFixture=$true
    try {Invoke-TailNovaCore $operationUnderTest;throw 'expected locked payload'} catch {Same $_.Exception.Message 'TN_BUSY'}
    finally {$script:lockFixture=$false}
    Same $services.TailNovaCore.State 'Running';Same $services.TailNovaCore.StartMode 'Auto';Same $services.Tailscale.State 'Stopped'
    Same $services.Count 2
}
'PASS: active/stopped/absent official backends, repair, rollback, uninstall, busy preflight and foreign ownership'
