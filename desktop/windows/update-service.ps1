# Called only by the installed core launcher. Update operations remain private-only; Switch actions are explicit.
param([Parameter(Mandatory)][ValidateSet('Status','Stop','Start','SwitchPrivateStatus','SwitchOfficialStatus','SwitchOfficialStop','SwitchOfficialStart')] [string]$Action)
$ErrorActionPreference = 'Stop'
try {
    $official=$Action -like 'SwitchOfficial*'
    $key=if($official){'Tailscale'}else{'TailNovaCore'}
    $svc=Get-CimInstance Win32_Service -Filter "Name='$key'"
    if($Action -like 'Switch*' -and !$svc -and $Action -like '*Status'){Write-Output 'Absent';exit 0}
    if($official){
        $expected=Join-Path ([Environment]::GetFolderPath('ProgramFiles')) 'Tailscale\tailscaled.exe'
        if(!$svc -or $svc.DisplayName -ne 'Tailscale' -or $svc.PathName -notin @($expected,('"'+$expected+'"'))){throw 'Unverified official Tailscale service'}
    }else{
    $expected=Join-Path ([Environment]::GetFolderPath('ProgramFiles')) 'TailNova\core\tailscaled.exe'
    if (!$svc -or $svc.DisplayName -ne 'TailNova networking core' -or
        $svc.PathName -notin @($expected, ('"'+$expected+'"'))) { throw 'Private service not installed or has unexpected image path.' }
    }
    if($Action -like 'Switch*Status'){
        if ($svc.StartMode -eq 'Disabled') {if($svc.State -eq 'Running'){'RunningDisabled'}elseif($svc.State -eq 'Stopped'){'Disabled'}else{'Busy'}}else{$svc.State};exit 0
    }
    switch ($Action) {
        'SwitchOfficialStart' {Start-Service Tailscale; (Get-Service Tailscale).WaitForStatus('Running',[TimeSpan]::FromSeconds(40))}
        'SwitchOfficialStop' {Stop-Service Tailscale; (Get-Service Tailscale).WaitForStatus('Stopped',[TimeSpan]::FromSeconds(40))}
        'Status' { Write-Output $svc.State }
        'Stop'  { Stop-Service TailNovaCore; (Get-Service TailNovaCore).WaitForStatus('Stopped',[TimeSpan]::FromSeconds(40)) }
        'Start' { Start-Service TailNovaCore; (Get-Service TailNovaCore).WaitForStatus('Running',[TimeSpan]::FromSeconds(40)) }
    }
} catch { [Console]::Error.WriteLine($_.Exception.Message); exit 1 }
