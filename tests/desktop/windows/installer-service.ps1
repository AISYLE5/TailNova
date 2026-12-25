# Exercise the real installer logic with in-memory SCM and registry adapters.
# No system service, networking, process or registry change occurs.
$ErrorActionPreference='Stop'
. "$PSScriptRoot\..\..\..\desktop\windows\core-service.ps1"
$pf=[Environment]::GetFolderPath('ProgramFiles')
$ourImage=Join-Path $pf 'TailNova\core\tailscaled.exe'
$officialImage=Join-Path $pf 'Tailscale\tailscaled.exe'
function Same($a,$b) { if ([string]$a -cne [string]$b) {throw "Expected '$b', got '$a'"} }
function Reset-Fixture {
    $script:services=@{};$script:prior=$null;$script:marker=$false
    $script:failApi=$false;$script:api=0;$script:starts=@();$script:failOfficial=$false;$script:conflictAt=''
}
function Fixture($Name,$Image,$Title,$Status,$Mode) {
    $services[$Name]=[pscustomobject]@{Name=$Name; DisplayName=$Title; PathName=('"'+$Image+'"');State=$Status;StartMode=$Mode}
}
function Read-Scm($Name) { if($script:failOfficial -and $Name -eq "Tailscale"){throw "fixture warning query failed"}; $services[$Name] }
function Get-Process {return $null}
function Stop-TailNovaClients($r) {}
function Test-ReplaceablePayload($r) {if($script:lockFixture){throw 'TN_BUSY'}}
function Test-Path {param($LiteralPath,$PathType); return $LiteralPath -eq $ourImage}
function Set-Service {param($Name,$StartupType);Same $Name 'TailNovaCore';$services[$Name].StartMode=if($StartupType -eq "Automatic"){"Auto"}else{$StartupType}}
function Stop-Scm($Service) {Same $Service.Name 'TailNovaCore';$Service.State='Stopped'}
function Start-Service {param($Name,$ErrorAction);Same $Name 'TailNovaCore';$services[$Name].State='Running';$script:starts+=@($Name);if($script:conflictAt -eq 'Start'){Fixture Tailscale $officialImage Tailscale Running Auto;$services[$Name].State='Stopped';throw 'fixture own core stopped at launch'}}
function New-Service {param($Name,$BinaryPathName,$DisplayName,$StartupType); Same $Name 'TailNovaCore';Same $BinaryPathName ('"'+$ourImage+'"');Fixture $Name $ourImage $DisplayName 'Stopped' $(if($StartupType -eq 'Automatic'){'Auto'}else{$StartupType})}
function Get-Service {param($Name);$o=[pscustomobject]@{};$o| Add-Member ScriptMethod WaitForStatus {param($state,$timeout)};$o}
function Delete-Scm($Name) { Same $Name "TailNovaCore"; $services.Remove($Name) }
function Wait-CoreApi($Binary) {Same $Binary $ourImage;$script:api++;if($script:conflictAt -eq 'Api'){Fixture Tailscale $officialImage Tailscale Running Auto;throw 'fixture own core stopping'};if($script:conflictAt -eq 'CleanStop'){$services.TailNovaCore.State='Stopped';$services.TailNovaCore|Add-Member -Force NoteProperty ExitCode 0;return 'OwnedStopped'};if ($script:failApi) {throw 'fixture not ready'};return 'Owned'}

Reset-Fixture
Same (Official-Conflict) $false
Same (Invoke-TailNovaCore Start) 'Owned'
Same $services.TailNovaCore.State 'Running'
Same $api 1
Same (Invoke-TailNovaCore Remove) 'Removed'
Same $services.Count 0

# Official activity blocks starting TailNova, never changes the official service.
foreach ($state in 'Running','Start Pending','Stop Pending','Paused','Pause Pending','Continue Pending','Stopped','Unknown') {foreach ($mode in 'Auto','Manual','Disabled') {
    Reset-Fixture
    Fixture Tailscale $officialImage Tailscale $state $mode
    $official=($state -ne 'Stopped')
    $backend=if($official){'ConflictStopped'}else{'Owned'}
    Same (Official-Conflict) $official
    foreach($attempt in 1,2) {
        Same (Invoke-TailNovaCore Prepare) 'Prepared'
        Same (Invoke-TailNovaCore Start) $backend
        Same $services.Tailscale.State $state
        Same $services.Tailscale.StartMode $mode
        Same $services.TailNovaCore.State $(if($official){'Stopped'}else{'Running'})
        Same $services.TailNovaCore.StartMode 'Auto'
    }
    Same $api $(if($official){0}else{2})
    Same $script:starts.Count $(if($official){0}else{2})
    Same (Invoke-TailNovaCore Remove) 'Removed'
    Same $services.Tailscale.State $state; Same $services.Tailscale.StartMode $mode
    Same $services.Count 1
}}
# Both stopped-service repair modes preserve their prior startup state.
foreach($state in 'Stopped','Start Pending') {
    Reset-Fixture
    Fixture Tailscale $officialImage Tailscale $state Auto
    Fixture TailNovaCore $ourImage $script:label Stopped Manual
    Same (Invoke-TailNovaCore Start @{Owned=$true;Running=$false;Mode='Manual'}) $(if($state -eq 'Stopped'){'OwnedStopped'}else{'ConflictStopped'})
    Same $services.Tailscale.State $state;Same $services.Tailscale.StartMode 'Auto'
    Same $services.TailNovaCore.State 'Stopped';Same $services.TailNovaCore.StartMode 'Manual'
    Same $script:starts.Count 0
    Same (Invoke-TailNovaCore Remove) 'Removed'
    Same $services.Tailscale.State $state;Same $services.Tailscale.StartMode 'Auto'
}
# Conflict arriving after installer preflight is also a committed, stopped install.
foreach($phase in 'Start','Api') {
    Reset-Fixture
    $script:conflictAt=$phase
    Same (Invoke-TailNovaCore Start) 'ConflictStopped'
    Same $services.TailNovaCore.State 'Stopped'
    Same $services.Tailscale.State 'Running'
    Same $services.Tailscale.StartMode 'Auto'
    Same $script:starts.Count 1
    Same (Invoke-TailNovaCore Remove) 'Removed'
    Same $services.Tailscale.State 'Running'
}
Reset-Fixture
$script:failOfficial=$true
Same (Official-Conflict) $true
Same (Invoke-TailNovaCore Start) 'ConflictStopped'
Same $services.TailNovaCore.State 'Stopped'
Same $script:starts.Count 0
Same (Invoke-TailNovaCore Remove) "Removed"
Reset-Fixture
$script:conflictAt='CleanStop'
Same (Invoke-TailNovaCore Start) 'OwnedStopped'
Same $services.TailNovaCore.State 'Stopped'
Same $script:starts.Count 1
Same (Invoke-TailNovaCore Remove) 'Removed'
Reset-Fixture
$script:failApi=$true
try {Invoke-TailNovaCore Start;throw 'expected rollback'} catch {Same $_.Exception.Message 'fixture not ready'}
Same $services.Count 0
# An official-name service with a foreign image is still only a warning.
Reset-Fixture
Fixture Tailscale 'C:\Other\service.exe' 'Different' Running Auto
Same (Official-Conflict) $true
Same (Invoke-TailNovaCore Start) 'ConflictStopped'
Same $services.TailNovaCore.State 'Stopped'
Same (Invoke-TailNovaCore Remove) 'Removed'
Same $services.Tailscale.State 'Running';Same $services.Tailscale.StartMode 'Auto'
Reset-Fixture
Fixture TailNovaCore 'C:\Other\service.exe' 'Different' Running Auto
try {Invoke-TailNovaCore Start;throw 'expected refusal'} catch {Same $_.Exception.Message 'TN_OTHER'}
Same $services.TailNovaCore.State 'Running';Same $api 0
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
'PASS: active/pending/paused/stopped/absent official conflicts and late activation, repair, rollback, uninstall, busy preflight and foreign ownership'
