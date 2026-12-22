# Real staged file replacements in a disposable directory; all SCM calls are mocks.
$ErrorActionPreference='Stop'
. "$PSScriptRoot\..\..\desktop\windows\install-transaction.ps1"
$base=Join-Path ([IO.Path]::GetTempPath()) ('tailnova-transaction-'+[guid]::NewGuid().ToString('N'))
$root=Join-Path $base 'installed';$payload=Join-Path $base 'source'
function Assert($ok,[string]$why) {if (!$ok) {throw $why}}
function Set-Payload($at,$prefix) {
    foreach($sub in 'bin','core') {[void][IO.Directory]::CreateDirectory((Join-Path $at $sub))}
    foreach($n in $script:setupFiles) {[IO.File]::WriteAllText((Join-Path $at $n),"$prefix $n")}
}
function Check-Payload($prefix) {
    foreach($n in $script:setupFiles) {Assert (([IO.File]::ReadAllText((Join-Path $root $n))) -eq "$prefix $n") "$n not $prefix"}
}
function Get-SetupServiceState($r) {return @{Owned=$script:owned;Running=$script:running;Mode='Auto'}}
function Invoke-TailNovaCore($op) {
    if ($op -eq 'Prepare') {$script:prepares++;$script:running=$false;return}
    if ($op -eq 'Remove') {$script:owned=$false;$script:running=$false;return}
    if ($op -ne 'Start') {throw 'unexpected operation'}
    if ($script:failStart) {throw 'health failure'}
    $script:owned=$true;$script:running=$true
}
function Stop-SetupForRollback($r,$s) {$script:owned=$s.Owned;$script:running=$false}
function Resume-SetupService($s) {$script:running=$s.Running}
$realPublish=(Get-Command Publish-SetupFile).ScriptBlock
function Publish-SetupFile($source,$live,$backup) {
    $script:copies++
    if ($script:failAt -eq $script:copies) {throw 'write failure'}
    & $realPublish $source $live $backup
}
function MustFail([scriptblock]$op,$like) {
    try {& $op;throw 'unexpected success'} catch {if ($_.Exception.Message -notlike $like) {throw}}
}
try {
    Set-Payload $payload 'new'; Set-Payload $root 'old'
    $script:owned=$true;$script:running=$true;$script:prepares=0
    $unrelated=Join-Path $root 'do-not-touch';[IO.File]::WriteAllText($unrelated,'outside installer')
    $last=Join-Path $payload 'Uninstall.exe';[IO.File]::Delete($last)
    MustFail {Invoke-SetupTransaction $root $payload} 'Missing installer payload*'
    Check-Payload 'old';Assert ($script:running -and !$script:prepares) 'staging stopped service'
    Set-Payload $payload 'new'
    $lock=[IO.File]::Open((Join-Path $root '.core-update.lock'),'OpenOrCreate','ReadWrite','None')
    try {MustFail {Invoke-SetupTransaction $root $payload} 'TN_BUSY'} finally {$lock.Dispose()}
    Assert (!$script:prepares) 'began while independent updater held lock'
    $script:copies=0;$script:failAt=5
    MustFail {Invoke-SetupTransaction $root $payload} 'write failure'
    Check-Payload 'old';Assert $script:running 'repair did not restart previous service'
    $script:failAt=-1;$script:failStart=$true;$script:running=$false
    MustFail {Invoke-SetupTransaction $root $payload} 'health failure'
    Check-Payload 'old';Assert (!$script:running) 'deliberately stopped service was started'
    $script:failStart=$false
    Invoke-SetupTransaction $root $payload
    Check-Payload 'new';Assert $script:running 'successful install did not start service'
    Assert ([IO.File]::Exists($unrelated)) 'unmanaged file lost'
    Assert (![IO.Directory]::Exists((Join-Path $root '.install-transaction'))) 'transaction not cleaned'
    # Simulate termination after one atomic replacement; use the real journal reader.
    $work=Join-Path $root '.install-transaction';$new=Join-Path $work 'new';$prior=Join-Path $work 'prior'
    Set-Payload $new 'next'
    foreach($sub in 'bin','core') {[void][IO.Directory]::CreateDirectory((Join-Path $prior $sub))}
    $journal=@{Present=$script:setupFiles;Service=@{Owned=$true;Running=$true;Mode='Auto'}}
    [IO.File]::WriteAllText((Join-Path $work 'state.json'),($journal | ConvertTo-Json -Depth 3))
    $n=$script:setupFiles[0]; & $realPublish (Join-Path $new $n) (Join-Path $root $n) (Join-Path $prior $n)
    $script:running=$false;Restore-SetupWork $root $work
    Check-Payload 'new';Assert $script:running 'interrupted setup not recovered'
    $lock=[IO.File]::Open((Join-Path $root '.core-update.lock'),'Open','ReadWrite','None')
    try {MustFail {Invoke-SetupRemoval $root} 'TN_BUSY'} finally {$lock.Dispose()}
    Check-Payload 'new'
    $null=Invoke-SetupRemoval $root
    Assert ([IO.File]::Exists($unrelated)) 'uninstaller removed unmanaged file'
    foreach($n in $script:setupFiles) {
        if ($n -ne 'Uninstall.exe') {Assert (![IO.File]::Exists((Join-Path $root $n))) "uninstaller left $n"}
    }
    $root=Join-Path $base 'fresh';$script:owned=$false;$script:running=$false;$script:copies=0;$script:failAt=4
    MustFail {Invoke-SetupTransaction $root $payload} 'write failure'
    foreach($n in $script:setupFiles) {Assert (![IO.File]::Exists((Join-Path $root $n))) "fresh rollback left $n"}
    Assert (!$script:owned -and !$script:running) 'fresh rollback left a service'
    'PASS: staged extraction, exclusivity, write failure, service failure, stopped-state preservation, interrupted recovery, fresh install'
} finally {
    $parent=[IO.Path]::GetFullPath([IO.Path]::GetTempPath()).TrimEnd('\')
    if ([IO.Path]::GetDirectoryName([IO.Path]::GetFullPath($base)) -eq $parent -and [IO.Path]::GetFileName($base) -match '^tailnova-transaction-[0-9a-f]{32}$' -and [IO.Directory]::Exists($base)) {
        [IO.Directory]::Delete($base,$true)
    }
}
