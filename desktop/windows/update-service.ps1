# Called only by the installed core updater. Never switch, install or start official Tailscale.
param([Parameter(Mandatory)][ValidateSet('Status','Stop','Start')] [string]$Action)
$ErrorActionPreference = 'Stop'
try {
    $svc=Get-CimInstance Win32_Service -Filter "Name='TailNovaCore'"
    $expected=Join-Path ([Environment]::GetFolderPath('ProgramFiles')) 'TailNova\core\tailscaled.exe'
    if (!$svc -or $svc.DisplayName -ne 'TailNova networking core' -or
        $svc.PathName -notin @($expected, ('"'+$expected+'"'))) { throw 'Private service not installed or has unexpected image path.' }
    switch ($Action) {
        'Status' { Write-Output $svc.State }
        'Stop'  { Stop-Service TailNovaCore; (Get-Service TailNovaCore).WaitForStatus('Stopped',[TimeSpan]::FromSeconds(40)) }
        'Start' { Start-Service TailNovaCore; (Get-Service TailNovaCore).WaitForStatus('Running',[TimeSpan]::FromSeconds(40)) }
    }
} catch { [Console]::Error.WriteLine($_.Exception.Message); exit 1 }
