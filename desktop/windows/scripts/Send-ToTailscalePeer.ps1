<#
.SYNOPSIS
    Send one or more files/folders to an online Tailscale peer.
    Installed by TailBridge for Windows at %LOCALAPPDATA%\TailBridge\.

.DESCRIPTION
    This script is the command behind the File Explorer context menu
    "Send to Tailscale peer". It lists online Tailscale peers, lets you
    pick one when more than one is online, and runs `tailscale file cp`
    for every path passed on the command line.

.PARAMETER Path
    One or more file or folder paths passed by Windows Explorer.

.NOTES
    Safe location: %LOCALAPPDATA%\TailBridge\
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true, ValueFromRemainingArguments = $true)]
    [string[]]$Path
)

$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\TailBridge.Common.ps1"
$Script:LogFile = "$Script:TBDir\logs\send.log"

function Show-PeerPicker {
    param([pscustomobject[]]$Peers)
    Add-Type -AssemblyName System.Windows.Forms
    $form = New-Object System.Windows.Forms.Form
    $form.Text         = 'TailBridge — choose peer'
    $form.Size         = New-Object System.Drawing.Size(420, 320)
    $form.StartPosition = 'CenterScreen'
    $form.FormBorderStyle = 'FixedDialog'
    $form.MaximizeBox = $false

    $lbl = New-Object System.Windows.Forms.Label
    $lbl.Text = 'More than one peer is online. Choose where to send:'
    $lbl.Location = New-Object System.Drawing.Point(12, 12)
    $lbl.AutoSize = $true
    $form.Controls.Add($lbl)

    $list = New-Object System.Windows.Forms.ListBox
    $list.Location = New-Object System.Drawing.Point(12, 40)
    $list.Size = New-Object System.Drawing.Size(380, 200)
    foreach ($p in $Peers) {
        $list.Items.Add("$($p.Name)  ($($p.IP))") | Out-Null
    }
    $form.Controls.Add($list)

    $btnOK = New-Object System.Windows.Forms.Button
    $btnOK.Text = 'OK'
    $btnOK.DialogResult = [System.Windows.Forms.DialogResult]::OK
    $btnOK.Location = New-Object System.Drawing.Point(232, 256)
    $form.Controls.Add($btnOK)

    $btnCancel = New-Object System.Windows.Forms.Button
    $btnCancel.Text = 'Cancel'
    $btnCancel.DialogResult = [System.Windows.Forms.DialogResult]::Cancel
    $btnCancel.Location = New-Object System.Drawing.Point(312, 256)
    $form.Controls.Add($btnCancel)

    $form.AcceptButton = $btnOK
    $form.CancelButton = $btnCancel

    $result = $form.ShowDialog()
    if ($result -eq [System.Windows.Forms.DialogResult]::OK -and $list.SelectedIndex -ge 0) {
        return $Peers[$list.SelectedIndex]
    }
    return $null
}

try {
    $tailscale = Get-TailBridgeCli
    $raw = & $tailscale status --json 2>&1
    if ($LASTEXITCODE -ne 0) {
        Write-TailBridgeLog "ERROR: tailscale status failed: $raw"
        throw 'tailscale status failed'
    }

    $status = $raw | ConvertFrom-Json -ErrorAction Stop
    $peerList = @(
        foreach ($entry in $status.Peer.psobject.Properties) {
            $peer = $entry.Value
            if (!$peer.Online -or !$peer.TailscaleIPs) { continue }
            $name = if ($peer.DNSName) { $peer.DNSName.TrimEnd('.') } else { $peer.HostName }
            [pscustomobject]@{ Name = $name; IP = $peer.TailscaleIPs[0] }
        }
    )

    if ($peerList.Count -eq 0) {
        Write-TailBridgeLog 'ERROR: no online Tailscale peers found.'
        Add-Type -AssemblyName System.Windows.Forms
        [System.Windows.Forms.MessageBox]::Show('No online Tailscale peers found.', 'TailBridge', [System.Windows.Forms.MessageBoxButtons]::OK, [System.Windows.Forms.MessageBoxIcon]::Warning)
        exit 1
    }

    $chosen = if ($peerList.Count -eq 1) { $peerList[0] } else { Show-PeerPicker -Peers $peerList }
    if (-not $chosen) {
        Write-TailBridgeLog 'User cancelled peer selection.'
        exit 0
    }

    Write-TailBridgeLog "Selected peer: $($chosen.Name) ($($chosen.IP))"

    foreach ($target in $Path) {
        if (-not (Test-Path -LiteralPath $target)) {
            Write-TailBridgeLog "SKIP: path does not exist: $target"
            continue
        }
        Write-TailBridgeLog "Sending: $target  ->  $($chosen.Name)"
        & $tailscale file cp -- $target "$($chosen.IP):" 2>&1
        if ($LASTEXITCODE -eq 0) {
            Write-TailBridgeLog "OK: $target"
        } else {
            Write-TailBridgeLog "FAILED: $target"
        }
    }
}
catch {
    Write-TailBridgeLog "FATAL: $($_.Exception.Message)"
    Add-Type -AssemblyName System.Windows.Forms
    [System.Windows.Forms.MessageBox]::Show("TailBridge error:`n`n$($_.Exception.Message)", 'TailBridge', [System.Windows.Forms.MessageBoxButtons]::OK, [System.Windows.Forms.MessageBoxIcon]::Error)
    exit 1
}
