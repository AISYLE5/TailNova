# Called only by elevated setup; all journal paths are fixed under the protected
# install root. Duplicating files (including the uninstaller) never stops the core.
$script:setupFiles=@('TailNova.exe','bin\tailnova.exe','core\tailscale.exe','core\tailscaled.exe','core\wintun.dll','core\LICENSE','core\THIRD-PARTY.md','core\WINTUN-LICENSE.txt','core\seed.json','Uninstall.exe')
function Assert-SetupPath([string]$Path) {
    # Never follow a junction/symlink when writing or cleaning installation files.
    try {$attr=[IO.File]::GetAttributes($Path)}
    catch [IO.FileNotFoundException] {return}
    catch [IO.DirectoryNotFoundException] {return}
    if ($attr -band [IO.FileAttributes]::ReparsePoint) {throw "Unexpected reparse point: $Path"}
}
function Check-SetupTree([string]$Root) {
    Assert-SetupPath $Root
    foreach($sub in 'bin','core') {Assert-SetupPath (Join-Path $Root $sub)}
    foreach($name in $script:setupFiles) {Assert-SetupPath (Join-Path $Root $name)}
}
function Clear-SetupWork([string]$Work) {
    # Delete only our exact files. Unknown content is never removed recursively.
    Assert-SetupPath $Work
    foreach($bucket in 'new','prior') {
        $path=Join-Path $Work $bucket
        Check-SetupTree $path
        foreach($name in $script:setupFiles) {
            $file=Join-Path $path $name
            if ([IO.File]::Exists($file)) {[IO.File]::Delete($file)}
        }
        foreach($sub in 'bin','core') {
            $p=Join-Path $path $sub
            if ([IO.Directory]::Exists($p)) {[IO.Directory]::Delete($p)}
        }
        if ([IO.Directory]::Exists($path)) {[IO.Directory]::Delete($path)}
    }
    # Keep the commit sentinel until prior/new trees AND the journal are gone.
    foreach($name in 'state.tmp','state.json','committed') {
        $p=Join-Path $Work $name
        Assert-SetupPath $p
        if ([IO.File]::Exists($p)) {[IO.File]::Delete($p)}
    }
    if ([IO.Directory]::Exists($Work)) {[IO.Directory]::Delete($Work)}
}
function Publish-SetupFile([string]$Source,[string]$Live,[string]$Backup) {
    if ([IO.File]::Exists($Live)) {
        # An existing file and its backup change together, on the same volume.
        [IO.File]::Replace($Source,$Live,$Backup)
    } else { [IO.File]::Move($Source,$Live) }
}
function Get-SetupServiceState([string]$Root) {
    $s=Read-Scm $script:dedicated
    if ($s -and !(Path-Matches $s (Join-Path $Root 'core\tailscaled.exe') $script:label)) {throw 'TN_OTHER'}
    if ($s -and ($s.State -notin 'Running','Stopped' -or $s.StartMode -notin 'Auto','Manual','Disabled')) {throw 'TN_BUSY'}
    return @{Owned=[bool]$s;Running=($s -and $s.State -eq 'Running');Mode=if ($s) {[string]$s.StartMode} else {''}}
}
function Stop-SetupForRollback([string]$Root,$State) {
    $s=Read-Scm $script:dedicated
    if ($s) {
        if (!(Path-Matches $s (Join-Path $Root 'core\tailscaled.exe') $script:label)) {throw 'TN_OTHER'}
        Set-Service -Name $script:dedicated -StartupType Disabled
        Stop-Scm $s
        if (!$State.Owned) {Delete-Scm $script:dedicated}
    }

}
function Resume-SetupService($State) {
    if (!$State.Owned) {return}
    $mode=@{Auto='Automatic';Manual='Manual';Disabled='Disabled'}[[string]$State.Mode]
    if (!$mode) {throw 'Invalid prior service state'}
    Set-Service -Name $script:dedicated -StartupType $mode
    if ($State.Running -and (Read-Scm $script:dedicated).State -ne 'Running' -and !(Official-Conflict)) {
        try {Start-Service -Name $script:dedicated -ErrorAction Stop} catch {
            # Never restart a rolled-back older core while official Tailscale
            # is active, including if the conflict arrived at the start call.
            if (!(Official-Conflict)) {throw}
        }
    }
}
function Restore-SetupWork([string]$Root,[string]$Work) {
    Assert-SetupPath $Work
    if (![IO.Directory]::Exists($Work)) {return}
    $journal=Join-Path $Work 'state.json'; $commit=Join-Path $Work 'committed'
    Assert-SetupPath $journal; Assert-SetupPath $commit
    if ([IO.File]::Exists($journal) -and ![IO.File]::Exists($commit)) {
        Check-SetupTree $Root
        Check-SetupTree (Join-Path $Work 'prior'); Check-SetupTree (Join-Path $Work 'new')
        $state=([IO.File]::ReadAllText($journal) | ConvertFrom-Json)
        if (@($state.Present | Where-Object {$_ -and $_ -notin $script:setupFiles}).Count) {throw 'Invalid file in setup journal'}
        # If Prepare failed its busy preflight, or died during it, no file has
        # moved yet. Do not stop a working service just to release the journal.
        $changed=$false
        foreach($name in $script:setupFiles) {
            if (![IO.File]::Exists((Join-Path (Join-Path $Work 'new') $name))) {$changed=$true;break}
        }
        if ($changed) {
            Stop-SetupForRollback $Root $state.Service
            foreach($name in $script:setupFiles) {
                $live=Join-Path $Root $name; $bak=Join-Path (Join-Path $Work 'prior') $name
                if ([IO.File]::Exists($bak)) {
                    if ([IO.File]::Exists($live)) {[IO.File]::Delete($live)}
                    [IO.File]::Move($bak,$live)
                } elseif ($name -notin $state.Present -and [IO.File]::Exists($live)) {
                    [IO.File]::Delete($live)
                }
            }
        }
        Resume-SetupService $state.Service
        # Mark completed rollback before deleting staging data. Repeated recovery
        # after interrupted cleanup must not undo an already-restored service.
        [IO.File]::WriteAllText($commit,'rolled back')
    }
    Clear-SetupWork $Work
}
function Invoke-SetupTransaction([string]$Root,[string]$Payload) {
    Check-SetupTree $Root; Check-SetupTree $Payload
    [void][IO.Directory]::CreateDirectory($Root)
    $lock=Join-Path $Root '.core-update.lock'; Assert-SetupPath $lock
    try {$handle=[IO.File]::Open($lock,'OpenOrCreate','ReadWrite','None')} catch [IO.IOException] {throw 'TN_BUSY'}
    try {
        if ([IO.File]::Exists((Join-Path $Root '.core-was-running')) -or [IO.Directory]::Exists((Join-Path $Root '.core-previous'))) {
            throw 'An interrupted core update must be recovered with tailnova update --recover.'
        }
        $work=Join-Path $Root '.install-transaction'
        Restore-SetupWork $Root $work
        try {
            $new=Join-Path $work 'new'; $prior=Join-Path $work 'prior'
            foreach($d in $new,$prior) {
                foreach($sub in 'bin','core') {[void][IO.Directory]::CreateDirectory((Join-Path $d $sub))}
            }
            $present=@()
            foreach($name in $script:setupFiles) {
                $source=Join-Path $Payload $name
                if (![IO.File]::Exists($source) -or ([IO.FileInfo]$source).Length -eq 0) {throw "Missing installer payload: $name"}
                [IO.File]::Copy($source,(Join-Path $new $name))
                if ([IO.File]::Exists((Join-Path $Root $name))) {$present+=@($name)}
            }
            $state=@{Present=@($present);Service=(Get-SetupServiceState $Root)}
            $tmp=Join-Path $work 'state.tmp'
            [IO.File]::WriteAllText($tmp,($state | ConvertTo-Json -Depth 3 -Compress))
            [IO.File]::Move($tmp,(Join-Path $work 'state.json'))
            $null=Invoke-TailNovaCore Prepare
            foreach($sub in 'bin','core') {[void][IO.Directory]::CreateDirectory((Join-Path $Root $sub))}
            foreach($name in $script:setupFiles) {
                Publish-SetupFile (Join-Path $new $name) (Join-Path $Root $name) (Join-Path $prior $name)
            }
            $installedMode=Invoke-TailNovaCore Start $state.Service
            [IO.File]::WriteAllText((Join-Path $work 'committed'),'installed')
        } catch {
            $cause=$_.Exception.Message
            try {Restore-SetupWork $Root $work}
            catch {throw ("Setup failed: "+$cause+"; recovery incomplete; rerun setup: "+$_.Exception.Message)}
            throw $cause
        }
        Clear-SetupWork $work
        return $installedMode
    } finally {$handle.Dispose()}
}

function Invoke-SetupRemoval([string]$Root) {
    Check-SetupTree $Root
    # No data may be uninstalled from a partial interleaved app/core transaction.
    # Keep the same open handle until the installed updater and seed are gone.
    if (![IO.Directory]::Exists($Root)) {return (Invoke-TailNovaCore Remove)}
    $lock=Join-Path $Root '.core-update.lock'; Assert-SetupPath $lock
    try {$handle=[IO.File]::Open($lock,'OpenOrCreate','ReadWrite','None')} catch [IO.IOException] {throw 'TN_BUSY'}
    try {
        if ([IO.File]::Exists((Join-Path $Root '.core-was-running')) -or [IO.Directory]::Exists((Join-Path $Root '.core-previous'))) {
            throw 'An interrupted core update must be recovered with tailnova update --recover.'
        }
        Restore-SetupWork $Root (Join-Path $Root '.install-transaction')
        $null=Invoke-TailNovaCore Remove
        foreach($name in $script:setupFiles) {
            # NSIS removes its own executable after registration/shortcut cleanup.
            if ($name -eq 'Uninstall.exe') {continue}
            $p=Join-Path $Root $name
            if ([IO.File]::Exists($p)) {[IO.File]::Delete($p)}
        }
        foreach($sub in 'bin','core') {
            $p=Join-Path $Root $sub
            if ([IO.Directory]::Exists($p) -and ![IO.Directory]::GetFileSystemEntries($p).Length) {[IO.Directory]::Delete($p)}
        }
        return 'Removed'
    } finally {$handle.Dispose()}
}
