# Receive once, or let the CLI block until files arrive.
[CmdletBinding()]
param([switch]$Watch)

$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\TailBridge.Common.ps1"
$Script:LogFile = "$Script:TBDir\logs\receive.log"
$received = "$Script:TBDir\Received"

try {
    $tailscale = Get-TailBridgeCli
    New-Item -ItemType Directory -Path $received -Force | Out-Null
    $options = @('--conflict=rename')
    if ($Watch) { $options += '--loop' }
    do {
        try {
            & $tailscale file get @options $received
            if ($LASTEXITCODE -ne 0) { throw "tailscale file get exited with $LASTEXITCODE" }
        } catch {
            if (!$Watch) { throw }
            Write-TailBridgeLog "Receive error: $($_.Exception.Message)"
        }
        # A stopped daemon can cause --loop to return immediately.
        if ($Watch) { Start-Sleep -Seconds 10 }
    } while ($Watch)
} catch {
    Write-TailBridgeLog "FATAL: $($_.Exception.Message)"
    exit 1
}
