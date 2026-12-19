<#
.SYNOPSIS
    Installs TailBridge for Windows: File Explorer context menu, logs dir,
    and an always-on receive watcher.

.DESCRIPTION
    Creates %LOCALAPPDATA%\TailBridge\ and registers "Send to Tailscale peer"
    for files and folders in File Explorer.

    Safe location: %LOCALAPPDATA%\TailBridge\

.PARAMETER InstallReceiveWatcher
    Register a Scheduled Task that runs Receive-TailscaleFiles.ps1 -Watch
    at logon. The CLI waits for incoming transfers.
#>
[CmdletBinding()]
param(
    [switch]$InstallReceiveWatcher
)

$ErrorActionPreference = 'Stop'
$Script:TBDir = "$env:LOCALAPPDATA\TailBridge"

if (-not (Test-Path -Path $Script:TBDir)) { New-Item -ItemType Directory -Path $Script:TBDir -Force | Out-Null }
$dirs = @('logs','Received','Temp')
foreach ($d in $dirs) {
    $p = Join-Path $Script:TBDir $d
    if (-not (Test-Path -Path $p)) { New-Item -ItemType Directory -Path $p -Force | Out-Null }
}

function Write-Log {
    param([string]$Message)
    $stamp = Get-Date -Format 'yyyy-MM-dd HH:mm:ss'
    "$stamp  $Message"
}

# --- registry helper ---------------------------------------------------------
function Set-ShellCommand {
    param([string]$RootKey, [string]$MenuName, [string]$Command)
    $path = "Software\Classes\$RootKey\shell\$MenuName"
    $menu = [Microsoft.Win32.Registry]::CurrentUser.CreateSubKey($path)
    try {
        $menu.SetValue('', $MenuName)
        $menu.SetValue('MultiSelectModel', 'Document')
        $cmdKey = $menu.CreateSubKey('command')
        try { $cmdKey.SetValue('', $Command) } finally { $cmdKey.Dispose() }
    } finally { $menu.Dispose() }
}

try {
    $ps1 = "$Script:TBDir\Send-ToTailscalePeer.ps1"
    foreach ($script in 'TailBridge.Common.ps1','Send-ToTailscalePeer.ps1','Receive-TailscaleFiles.ps1') {
        if (!(Test-Path -LiteralPath "$Script:TBDir\$script" -PathType Leaf)) { throw "Missing $script in $Script:TBDir" }
    }
    $cmd = "powershell.exe -WindowStyle Hidden -NoProfile -File `"$ps1`" `"%1`""

    Write-Log 'Registering File Explorer context menu for files (*)...'
    Set-ShellCommand -RootKey '*' -MenuName 'Send to Tailscale peer' -Command $cmd

    Write-Log 'Registering File Explorer context menu for folders (Directory)...'
    Set-ShellCommand -RootKey 'Directory' -MenuName 'Send to Tailscale peer' -Command $cmd

    if ($InstallReceiveWatcher) {
        Write-Log 'Registering receive watcher scheduled task...'
        $receive  = "$Script:TBDir\Receive-TailscaleFiles.ps1"
        $action   = New-ScheduledTaskAction -Execute 'powershell.exe' -Argument "-WindowStyle Hidden -NoProfile -File `"$receive`" -Watch"
        $trigger  = New-ScheduledTaskTrigger -AtLogOn
        $settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -StartWhenAvailable -RunOnlyIfNetworkAvailable -RestartCount 3 -RestartInterval (New-TimeSpan -Minutes 1)
        $principal = New-ScheduledTaskPrincipal -UserId "$env:USERDOMAIN\$env:USERNAME" -LogonType Interactive -RunLevel Limited
        $task = New-ScheduledTask -Action $action -Trigger $trigger -Principal $principal -Settings $settings
        Register-ScheduledTask -TaskName 'TailBridge Receive Watcher' -InputObject $task -Force | Out-Null
        Write-Log 'Scheduled task "TailBridge Receive Watcher" registered.'
        Write-Log "Incoming files are pulled automatically."
    }

    Write-Log 'Install complete.'
    Write-Log ""
    Write-Log "Scripts:        $Script:TBDir\"
    Write-Log "Right-click any file or folder -> 'Send to Tailscale peer'."
    if ($InstallReceiveWatcher) {
        Write-Log "Incoming files are pulled automatically by the watcher."
    } else {
        Write-Log "To pull incoming files manually, run: $Script:TBDir\Receive-TailscaleFiles.ps1"
        Write-Log "To watch continuously, run:   $Script:TBDir\Receive-TailscaleFiles.ps1 -Watch"
    }
}
catch {
    Write-Log "FATAL: $($_.Exception.Message)"
    exit 1
}
