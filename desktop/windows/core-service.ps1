# Elevated installer helper; Probe is read-only. No account state is copied.
param([ValidateSet('Probe','Install','Remove','AddCli','RemoveCli','CleanRegistration')][string]$Action = 'Probe', [string]$Payload)
$ErrorActionPreference = 'Stop'
$script:mark = 'HKLM:\SOFTWARE\TailNova\CoreSwitch'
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
function Get-OfficialSnapshot {
    $r=Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\Tailscale'
    if ($r.Start -notin 2,3,4) { throw 'Unsupported Tailscale startup type.' }
    [pscustomobject]@{ Startup=[int]$r.Start; Delayed=[int]($r.DelayedAutoStart -eq 1) }
}
function Suspend-Official($Service) {
    $cfg=Get-OfficialSnapshot
    if (!(Test-Path -LiteralPath $script:mark)) {
        # One protected registry value is the complete rollback record. Write
        # it before changing SCM, and never replace it on repair/upgrade.
        New-Item -Path $script:mark -Force | Out-Null
    }
    $r=Get-ItemProperty $script:mark
    if (!$r.Prior) {
        $wasRunning=[int]($Service.State -eq 'Running')
        New-ItemProperty $script:mark -Name Prior -Value "$($cfg.Startup),$($cfg.Delayed),$wasRunning" -PropertyType String -Force | Out-Null
    }
    Set-Service -Name Tailscale -StartupType Disabled
    Stop-Scm $Service
}
function Set-PriorMode($Mode) {
    & "$env:SystemRoot\System32\sc.exe" config Tailscale 'start=' $Mode | Out-Null
    if ($LASTEXITCODE) { throw 'Could not restore the official service startup mode.' }
}
function Restore-Official($Service,$KnownOfficial) {
    if (!(Test-Path -LiteralPath $script:mark)) { return }
    $prior=(Get-ItemProperty $script:mark).Prior
    # If the official client was removed/replaced or an administrator changed
    # its startup setting while installed, do not reconfigure or resurrect it.
    if ($KnownOfficial -and $prior -match '^([234]),([01]),([01])$' -and $Service.StartMode -eq 'Disabled') {
        $start=$Matches[1];$delayed=$Matches[2];$running=$Matches[3]
        $mode=switch ($start) { '2' { if ($delayed -eq '1') {'delayed-auto'} else {'auto'} }; '3' {'demand'}; '4' {'disabled'} }
        Set-PriorMode $mode
        if ($running -eq '1' -and $start -ne '4') { Start-Service Tailscale -ErrorAction Stop }
    }
    Remove-Item -LiteralPath $script:mark -ErrorAction Stop
}
function Wait-CoreApi($Binary) {
    $cli=Join-Path ([IO.Path]::GetDirectoryName([IO.Path]::GetDirectoryName($Binary))) 'core\tailscale.exe'
    $until=[DateTime]::UtcNow.AddSeconds(45)
    do {
        $p=New-Object Diagnostics.Process
        $p.StartInfo.FileName=$cli
        $p.StartInfo.Arguments='version --daemon'
        $p.StartInfo.UseShellExecute=$false
        $p.StartInfo.CreateNoWindow=$true
        $p.StartInfo.RedirectStandardOutput=$true
        $p.StartInfo.RedirectStandardError=$true
        try {
            [void]$p.Start()
            if ($p.WaitForExit(2500)) { if ($p.ExitCode -eq 0) { return } }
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
        Invoke-SetupTransaction $root $Payload
        return 'Installed'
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
            if ($owned) {Stop-Scm $ours}
            Test-ReplaceablePayload $root
        } catch {
            if ($wasRunning) {Start-Service $script:dedicated -ErrorAction Stop}
            throw
        }
        if ($Operation -eq 'Prepare') {return 'Prepared'}
        if ($owned) {Delete-Scm $script:dedicated}
        Restore-Official $other $official
        return 'Removed'
    }
    if ($unknown) {throw 'TN_OTHER'}
    if (!(Test-Path -LiteralPath $binary -PathType Leaf)) {throw 'TN_MISSING'}
    $created=$false
    try {
        if ($official) { Suspend-Official $other }
        if (!$owned) {
            New-Service -Name $script:dedicated -BinaryPathName ('"'+$binary+'"') -DisplayName $script:label -StartupType Automatic | Out-Null
            $created=$true
        }
        if ($owned) { Set-Service -Name $script:dedicated -StartupType Automatic }
        Start-Service -Name $script:dedicated
        (Get-Service $script:dedicated).WaitForStatus('Running',[TimeSpan]::FromSeconds(30))
        Wait-CoreApi $binary
        return 'Owned'
    } catch {
        $why=$_
        $failed=Read-Scm $script:dedicated
        if (Path-Matches $failed $binary $script:label) {
            Stop-Scm $failed
            if ($created) { Delete-Scm $script:dedicated }

        }
        if (!$owned -and $official) { Restore-Official (Read-Scm Tailscale) $true }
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
