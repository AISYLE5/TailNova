# Shared by the optional Explorer sender and Taildrop receiver.
$Script:TBDir = Join-Path $env:LOCALAPPDATA 'TailBridge'
New-Item -ItemType Directory -Path "$Script:TBDir\logs" -Force | Out-Null

function Write-TailBridgeLog {
    param([string]$Message)
    $stamp = Get-Date -Format 'yyyy-MM-dd HH:mm:ss'
    "$stamp  $Message" | Out-File -LiteralPath $Script:LogFile -Append -Encoding UTF8
}

function Get-TailBridgeCli {
    $exe = Join-Path $env:ProgramFiles 'Tailscale\tailscale.exe'
    if (Test-Path -LiteralPath $exe -PathType Leaf) { return $exe }
    return (Get-Command 'tailscale.exe' -CommandType Application -ErrorAction Stop).Source
}
