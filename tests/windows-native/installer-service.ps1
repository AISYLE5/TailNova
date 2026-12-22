# Exercise the real switch logic with in-memory SCM and registry adapters.
# No system service, networking, process or registry change occurs.
$ErrorActionPreference='Stop'
. "$PSScriptRoot\..\..\desktop\windows\core-service.ps1"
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
function Get-Process {return $null}
function Stop-TailNovaClients($r) {}
function Test-ReplaceablePayload($r) {if($script:lockFixture){throw 'TN_BUSY'}}
function Test-Path {param($LiteralPath,$PathType);if ($LiteralPath -eq $script:mark) {return $script:marker}; return $LiteralPath -eq $ourImage}
function New-Item {param($Path,[switch]$Force); Same $Path $script:mark;$script:marker=$true}
function Get-OfficialSnapshot { [pscustomobject]@{Startup=@{Auto=2;Manual=3;Disabled=4}[$services.Tailscale.StartMode]; Delayed=1} }
function Get-ItemProperty {param($Path);Same $Path $script:mark; [pscustomobject]@{Prior=$script:prior}}
function New-ItemProperty {param($Path,$Name,$Value,$PropertyType,[switch]$Force);Same $Path $script:mark;$script:prior=$Value}
function Remove-Item {param($LiteralPath,$ErrorAction);Same $LiteralPath $script:mark;$script:marker=$false;$script:prior=$null}
function Set-Service {param($Name,$StartupType);$services[$Name].StartMode=$StartupType}
function Stop-Scm($Service) {$Service.State='Stopped'}
function Start-Service {param($Name,$ErrorAction);$services[$Name].State='Running';$script:starts+=@($Name)}
function New-Service {param($Name,$BinaryPathName,$DisplayName,$StartupType); Same $Name 'TailNovaCore';Same $BinaryPathName ('"'+$ourImage+'"');Fixture $Name $ourImage $DisplayName 'Stopped' $StartupType}
function Get-Service {param($Name);$o=[pscustomobject]@{};$o| Add-Member ScriptMethod WaitForStatus {param($state,$timeout)};$o}
function Delete-Scm($Name) { $services.Remove($Name) }
function Set-PriorMode($Mode) {$services.Tailscale.StartMode=@{'delayed-auto'='Auto';'auto'='Auto';'demand'='Manual';'disabled'='Disabled'}[$Mode]}
function Wait-CoreApi($Binary) {Same $Binary $ourImage;$script:api++;if ($script:failApi) {throw 'fixture not ready'}}

Reset-Fixture
Same (Invoke-TailNovaCore Probe) 'Absent'
Same (Invoke-TailNovaCore Start) 'Owned'
Same $services.TailNovaCore.State 'Running'
Same $api 1
Same (Invoke-TailNovaCore Remove) 'Removed'
Same $services.Count 0

foreach ($state in 'Running','Stopped') {
    Reset-Fixture
    Fixture Tailscale $officialImage Tailscale $state 'Auto'
    Same (Invoke-TailNovaCore Probe) "Official$state"
    Same (Invoke-TailNovaCore Prepare) 'Prepared'
    Same $services.Tailscale.State $state
    Same (Invoke-TailNovaCore Start) 'Owned'
    Same $services.Tailscale.State 'Stopped'
    Same $services.Tailscale.StartMode 'Disabled'
    Same $services.TailNovaCore.State 'Running'
    $saved=$script:prior
    Same (Invoke-TailNovaCore Prepare) 'Prepared'
    Same (Invoke-TailNovaCore Start) 'Owned'
    Same $script:prior $saved
    Same ($starts -join ',') 'TailNovaCore,TailNovaCore'
    Same (Invoke-TailNovaCore Remove) 'Removed'
    Same $services.Tailscale.StartMode 'Auto'
    Same $services.Tailscale.State $state
    Same $services.Count 1
}
Reset-Fixture
Fixture Tailscale $officialImage Tailscale Running Manual
$script:failApi=$true
try { Invoke-TailNovaCore Start; throw 'expected rollback' } catch {Same $_.Exception.Message 'fixture not ready'}
Same $services.Tailscale.State 'Running';Same $services.Tailscale.StartMode 'Manual';Same $services.Count 1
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
    Same $services.TailNovaCore.State 'Running';Same $services.Tailscale.State 'Stopped'
    Same $services.Count 2
}
'PASS: exclusive install, switch, repair, rollback, uninstall, busy preflight and foreign ownership'
