# Elevated installer helper. No account state is copied.
param([ValidateSet('Install','Remove','AddCli','RemoveCli','CleanRegistration')][string]$Action, [string]$Payload)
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
function Official-Conflict {
    try {
        $other=Read-Scm Tailscale
        # A stopped service may be set to Auto without competing for networking.
        # An existing service in an unknown/unreported state is not verified
        # stopped, so fail closed without blocking file installation.
        return ($other -and $other.State -ne 'Stopped')
    } catch {
        # Fail closed for networking, not for installation. Files can be
        # installed, but no prior or new TailNova core may start when the
        # official service status cannot be safely determined.
        return $true
    }
}
# A conflict discovered after the initial probe is still a successful install.
# Stop only our verified service and never control Tailscale.
function Conflict-StopOwn($Binary) {
    if (!(Official-Conflict)) {return $false}
    $until=[DateTime]::UtcNow.AddSeconds(30)
    do {
        $s=Read-Scm $script:dedicated
        if (!(Path-Matches $s $Binary $script:label)) {throw 'TN_OTHER'}
        if ($s.State -eq 'Stopped') {Test-ReplaceablePayload ([IO.Path]::GetDirectoryName([IO.Path]::GetDirectoryName($Binary)));return $true}
        if ($s.State -in 'Running','Paused') {Stop-Scm $s;continue}
        Start-Sleep -Milliseconds 300
    } while ([DateTime]::UtcNow -lt $until)
    throw 'The bundled TailNova service did not stop after the conflict.'
}
function Clean-OwnStopped($Binary) {
    $s=Read-Scm $script:dedicated
    if (!(Path-Matches $s $Binary $script:label)) {throw 'TN_OTHER'}
    if ($s.State -ne 'Stopped' -or $null -eq $s.ExitCode -or $s.ExitCode -ne 0) {return $false}
    # A zero SCM exit is only a safe stopped install once the bundled image
    # and child are no longer held open.
    Test-ReplaceablePayload ([IO.Path]::GetDirectoryName([IO.Path]::GetDirectoryName($Binary)))
    return $true
}
function Wait-CoreApi($Binary) {
    $cli=Join-Path ([IO.Path]::GetDirectoryName([IO.Path]::GetDirectoryName($Binary))) 'core\tailscale.exe'
    $until=[DateTime]::UtcNow.AddSeconds(45)
    do {
        if (Conflict-StopOwn $Binary) {return 'ConflictStopped'}
        if (Clean-OwnStopped $Binary) {return 'OwnedStopped'}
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
function Invoke-TailNovaCore([string]$Operation,$Prior=$null) {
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
    $ours=Read-Scm $script:dedicated
    $owned=Path-Matches $ours $binary $script:label
    $unknown=($ours -and !$owned)
    if ($ours -and !$owned) { throw 'TN_OTHER' }
    if ($Operation -in 'Prepare','Remove') {
        if ($Operation -eq 'Prepare' -and $unknown) {throw 'TN_OTHER'}
        Stop-TailNovaClients $root
        $wasRunning=$owned -and $ours.State -eq 'Running'
        $priorMode=if($owned){@{Auto='Automatic';Manual='Manual';Disabled='Disabled'}[[string]$ours.StartMode]}
        try {
            if ($owned) {
                Set-Service -Name $script:dedicated -StartupType Disabled
                Stop-Scm $ours
            }
            Test-ReplaceablePayload $root
        } catch {
            if ($owned) {
                Set-Service -Name $script:dedicated -StartupType $priorMode
                if ($wasRunning -and !(Official-Conflict)) {Start-Service $script:dedicated -ErrorAction Stop}
            }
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
        $mode=if($Prior -and $Prior.Owned){@{Auto='Automatic';Manual='Manual';Disabled='Disabled'}[[string]$Prior.Mode]}else{'Automatic'}
        if (!$owned) {
            New-Service -Name $script:dedicated -BinaryPathName ('"'+$binary+'"') -DisplayName $script:label -StartupType $mode | Out-Null
            $created=$true
        } else {Set-Service -Name $script:dedicated -StartupType $mode}
        if (Conflict-StopOwn $binary) {return 'ConflictStopped'}
        if ($Prior -and $Prior.Owned -and !$Prior.Running) {return 'OwnedStopped'}
        try {
            Start-Service -Name $script:dedicated
        } catch {
            if (Conflict-StopOwn $binary) {return 'ConflictStopped'}
            throw
        }
        $until=[DateTime]::UtcNow.AddSeconds(30)
        do {
            if (Conflict-StopOwn $binary) {return 'ConflictStopped'}
            if (Clean-OwnStopped $binary) {return 'OwnedStopped'}
            if ((Read-Scm $script:dedicated).State -eq 'Running') {break}
            Start-Sleep -Milliseconds 300
        } while ([DateTime]::UtcNow -lt $until)
        if ((Read-Scm $script:dedicated).State -ne 'Running') {
            if (Conflict-StopOwn $binary) {return 'ConflictStopped'}
            throw 'The bundled TailNova service did not start.'
        }
        try {
            $result=Wait-CoreApi $binary
        } catch {
            if (Conflict-StopOwn $binary) {return 'ConflictStopped'}
            throw
        }
        if ($result -eq 'ConflictStopped' -or (Conflict-StopOwn $binary)) {return 'ConflictStopped'}
        if ($result -eq 'OwnedStopped' -or (Clean-OwnStopped $binary)) {return 'OwnedStopped'}
        return 'Owned'
    } catch {
        $why=$_
        $failed=Read-Scm $script:dedicated
        if (Path-Matches $failed $binary $script:label) {
            Set-Service -Name $script:dedicated -StartupType Disabled
            Stop-Scm $failed
            if ($created) { Delete-Scm $script:dedicated }

        }
        throw $why
    }
}
if ($MyInvocation.InvocationName -ne '.') {
    try {
        if (!$Action) {throw 'No installer operation was specified.'}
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
