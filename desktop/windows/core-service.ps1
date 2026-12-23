# Elevated installer helper; Probe is read-only. No account state is copied.
param([ValidateSet('Probe','Install','Remove','AddCli','RemoveCli','CleanRegistration')][string]$Action = 'Probe', [string]$Payload)
$ErrorActionPreference = 'Stop'
$script:dedicated = 'TailNovaCore'
$script:label = 'TailNova networking core'
. "$PSScriptRoot\install-clients.ps1"
. "$PSScriptRoot\install-transaction.ps1"

function Read-Scm($Name) {
    Get-CimInstance Win32_Service -Filter "Name='$Name'" -ErrorAction Stop
}
function Path-Matches($Service,[string]$Path,[string]$Label) {
    if (!$Service -or $Service.DisplayName -ne $Label) { return $false }
    $image = ([string]$Service.PathName).Trim()
    return ($image -eq $Path -or $image -eq ('"' + $Path + '"'))
}
function Stop-Scm($Service) {
    if ($Service -and $Service.State -ne 'Stopped') {
        Stop-Service $Service.Name -ErrorAction Stop
        (Get-Service $Service.Name).WaitForStatus('Stopped',[TimeSpan]::FromSeconds(30))
    }
}
function Delete-Scm($Name) {
    & "$env:SystemRoot\System32\sc.exe" delete $Name | Out-Null
    if ($LASTEXITCODE) { throw "Could not remove $Name." }
}
function Wait-CoreApi($Binary) {
    $cli=Join-Path ([IO.Path]::GetDirectoryName([IO.Path]::GetDirectoryName($Binary))) 'core\tailscale.exe'
    $until=[DateTime]::UtcNow.AddSeconds(45)
    do {
        $other=Read-Scm Tailscale
        if ($other -and $other.State -ne 'Stopped') {
            if (!(Path-Matches $other (Join-Path ([Environment]::GetFolderPath('ProgramFiles')) 'Tailscale\tailscaled.exe') 'Tailscale')) {throw 'TN_OTHER'}
            if ($other.State -eq 'Running') {return 'Official'}
            Start-Sleep -Milliseconds 300
            continue
        }
        $p=New-Object Diagnostics.Process
        $p.StartInfo.FileName=$cli
        $p.StartInfo.Arguments='version --daemon'
        $p.StartInfo.UseShellExecute=$false
        $p.StartInfo.CreateNoWindow=$true
        $p.StartInfo.RedirectStandardOutput=$true
        $p.StartInfo.RedirectStandardError=$true
        try {
            [void]$p.Start()
            if ($p.WaitForExit(2500)) { if ($p.ExitCode -eq 0) { return 'Owned' } }
            else { $p.Kill();$p.WaitForExit() }
        } finally { $p.Dispose() }
        Start-Sleep -Milliseconds 300
    } while ([DateTime]::UtcNow -lt $until)
    throw 'The private TailNova LocalAPI did not become ready.'
}
function Invoke-TailNovaCore([string]$Operation) {
    # The installer already checks the native OS (IsWow64Process2), not the
    # emulated x86 stub. Both supported native PowerShell hosts are 64-bit.
    if (![Environment]::Is64BitProcess -or $env:PROCESSOR_ARCHITECTURE -notin @('AMD64','ARM64')) { throw 'TN_ARCH' }
    $pf=[Environment]::GetFolderPath('ProgramFiles')
    if ($Operation -in 'AddCli','RemoveCli') {
        . "$PSScriptRoot\cli-path.ps1"
        Edit-TailNovaMachinePath $Operation (Join-Path $pf 'TailNova\bin')
        return 'CliPath'
    }
    $root=Join-Path $pf 'TailNova'
    if ($Operation -eq 'Install') {
        if (!$Payload) {throw 'TN_MISSING'}
        return (Invoke-SetupTransaction $root $Payload)
    }
    if ($Operation -eq 'CleanRegistration') {
        . "$PSScriptRoot\registry-cleanup.ps1"
        Clear-TailNovaDesktopRegistration $root
        return 'CleanRegistration'
    }
    $binary=Join-Path $pf 'TailNova\core\tailscaled.exe'
    $officialImage=Join-Path $pf 'Tailscale\tailscaled.exe'
    $ours=Read-Scm $script:dedicated
    $other=Read-Scm Tailscale
    $owned=Path-Matches $ours $binary $script:label
    $official=Path-Matches $other $officialImage 'Tailscale'
    $unknown=($ours -and !$owned) -or ($other -and !$official)
    if ($Operation -eq 'Probe') {
        if ($unknown) {return 'Unknown'}
        if ($official) { if ($other.State -eq 'Running') {return 'OfficialRunning'}; return 'OfficialStopped' }
        if ($owned) {return 'Owned'}
        return 'Absent'
    }
    if ($ours -and !$owned) { throw 'TN_OTHER' }
    if ($Operation -in 'Prepare','Remove') {
        if ($Operation -eq 'Prepare' -and $unknown) {throw 'TN_OTHER'}
        Stop-TailNovaClients $root
        $wasRunning=$owned -and $ours.State -eq 'Running'
        try {
            if ($owned) {
                Stop-Scm $ours
            }
            Test-ReplaceablePayload $root
        } catch {
            if ($wasRunning) {Start-Service $script:dedicated -ErrorAction Stop}
            throw
        }
        if ($Operation -eq 'Prepare') {return 'Prepared'}
        if ($owned) {Delete-Scm $script:dedicated}
        return 'Removed'
    }
    if ($unknown) {throw 'TN_OTHER'}
    if (!(Test-Path -LiteralPath $binary -PathType Leaf)) {throw 'TN_MISSING'}
    $created=$false
    try {
        if (!$owned) {
            New-Service -Name $script:dedicated -BinaryPathName ('"'+$binary+'"') -DisplayName $script:label -StartupType Automatic | Out-Null
            $created=$true
        }
        if ($owned) { Set-Service -Name $script:dedicated -StartupType Automatic }
        Start-Service -Name $script:dedicated
        (Get-Service $script:dedicated).WaitForStatus('Running',[TimeSpan]::FromSeconds(30))
        $now=Read-Scm Tailscale
        if ($now -and !(Path-Matches $now $officialImage 'Tailscale')) {throw 'TN_OTHER'}
        if ($now -and $now.State -eq 'Running') {return 'Official'}
        return (Wait-CoreApi $binary)
    } catch {
        $why=$_
        $failed=Read-Scm $script:dedicated
        if (Path-Matches $failed $binary $script:label) {
            Stop-Scm $failed
            if ($created) { Delete-Scm $script:dedicated }

        }
        throw $why
    }
}
if ($MyInvocation.InvocationName -ne '.') {
    try {
        if ($Action -eq 'Remove') {
            $root=Join-Path ([Environment]::GetFolderPath('ProgramFiles')) 'TailNova'
            [Console]::Out.Write((Invoke-SetupRemoval $root))
        } else {[Console]::Out.Write((Invoke-TailNovaCore $Action))}
        exit 0
    }
    catch {
        [Console]::Error.Write($_.Exception.Message)
        switch ($_.Exception.Message) {
            'TN_OTHER' {exit 20}; 'TN_TRAY' {exit 21}; 'TN_ARCH' {exit 22}; 'TN_MISSING' {exit 23}; 'TN_BUSY' {exit 24}; default {exit 1}
        }
    }
}
