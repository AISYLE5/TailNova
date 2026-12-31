# TailNova installer helpers. No generic process-name termination.
$script:collectorArgs='(?i)^\s*(?:"[^"]+"|\S+)\s+"?file"?\s+"?get"?\s+"?--conflict=rename"?\s+"?--loop"?\s+(?:"[^"]+"|\S+)\s*$'
function Get-TailNovaClients {
    @(Get-CimInstance Win32_Process -Filter "Name='TailNova.exe' OR Name='tailscale.exe'" -ErrorAction Stop)
}
function Test-AbandonedCollector($Item,[string]$Image) {
    if ($Item.ExecutablePath -ne $Image -or $Item.CommandLine -notmatch $script:collectorArgs) {return $false}
    $parent=Get-CimInstance Win32_Process -Filter ("ProcessId="+[uint32]$Item.ParentProcessId) -ErrorAction Stop
    return (!$parent -or ($parent.CreationDate -and $Item.CreationDate -and $parent.CreationDate -gt $Item.CreationDate))
}
function Get-SetupDesktopRole($Item,[string]$Gui) {
    if ($Item.ExecutablePath -ine $Gui -or !$Item.CommandLine) {return ''}
    $exe=[regex]::Escape($Gui);$leaf=[regex]::Escape([IO.Path]::GetFileName($Gui))
    if ($Item.CommandLine -notmatch ('(?i)^\s*(?:"(?:'+$exe+'|'+$leaf+')"|(?:'+$exe+'|'+$leaf+'))(?:\s+"?(?<mode>--receive|--menu|--desktop-open|--setup-open)"?)?\s*$')) {return ''}
    if ($Matches['mode'] -eq '--receive') {return 'Receiver'}
    return 'Settings'
}
function Stop-TailNovaClients([string]$AppRoot) {
    $gui=Join-Path $AppRoot 'TailNova.exe';$launcher=Join-Path $AppRoot 'bin\tailnova.exe'
    $image=Join-Path $AppRoot 'core\tailscale.exe'
    $session=(Get-Process -Id $PID).SessionId
    $clock=[Diagnostics.Stopwatch]::StartNew();$seen=@{}
    do {
        $clients=@(Get-TailNovaClients | Where-Object {$_.ExecutablePath -in @($gui,$image,$launcher)})
        if (!$clients.Count) {return}
        $unknown=@($clients | Where-Object {
            ($_.ExecutablePath -eq $launcher) -or
            ($_.ExecutablePath -eq $gui -and !(Get-SetupDesktopRole $_ $gui)) -or
            ($_.ExecutablePath -eq $image -and $_.CommandLine -notmatch $script:collectorArgs)
        }).Count -gt 0
        $app=$false
        if ($unknown) {Start-Sleep -Milliseconds 200;continue}
        foreach ($item in $clients) {
            if ($item.SessionId -ne $session) {continue}
            $role=Get-SetupDesktopRole $item $gui
            $orphan=(!$role -and $item.ExecutablePath -eq $image -and (Test-AbandonedCollector $item $image))
            if (!$role -and !$orphan) {continue}
            $p=Get-Process -Id $item.ProcessId -ErrorAction SilentlyContinue
            if (!$p) {continue}
            try {
                # Pin the actual process object and compare both identity fields.
                $null=$p.Handle
                if ($p.HasExited -or $p.Path -ine $item.ExecutablePath -or !$item.CreationDate -or
                    [Math]::Abs(($p.StartTime-$item.CreationDate).TotalMilliseconds) -ge 2) {continue}
                if ($orphan) {$p.Kill();[void]$p.WaitForExit(2000);continue}
                $app=$true
                $identity=('{0}:{1}' -f $p.Id,$p.StartTime.Ticks)
                if (!$seen.ContainsKey($identity)) {$seen[$identity]=$clock.Elapsed.TotalSeconds}
                $elapsed=$clock.Elapsed.TotalSeconds-$seen[$identity]
                if (-not ('TailNovaSetupWindows' -as [type])) {. "$PSScriptRoot\install-windows.ps1"}
                $window=$false
                if ($role -eq 'Receiver') {
                    $ack=[TailNovaSetupWindows]::QuitReceiver([uint32]$p.Id)
                    $window=$ack -ne 0
                    if ($ack -eq 2) {
                        # An old receiver only implements the session stop event.
                        # Never signal it based solely on a command line or basename.
                        try {
                            $event=[Threading.EventWaitHandle]::OpenExisting('Local\TailNova.Clipboard.Stop',[Security.AccessControl.EventWaitHandleRights]::Modify)
                            try {[void]$event.Set()} finally {$event.Dispose()}
                        } catch [Threading.WaitHandleCannotBeOpenedException] {} catch [UnauthorizedAccessException] {}
                    }
                } else {$window=[TailNovaSetupWindows]::CloseSettings([uint32]$p.Id)}
                # A windowless desktop remnant cannot accept WM_CLOSE. Only this
                # verified UI/receiver role may be reaped, never a live CLI/send.
                $headless=(!$window -and $elapsed -ge 6)
                if ($headless -and !$p.HasExited) {
                    $p.Kill();[void]$p.WaitForExit(2000)
                }
            } catch [InvalidOperationException] {if (!$p.HasExited) {throw}} finally {$p.Dispose()}
        }
        Start-Sleep -Milliseconds 200
    } while ($clock.Elapsed.TotalSeconds -lt 14)
    if ($app) {throw 'TN_TRAY'}
    throw 'TN_BUSY'
}
function Test-ReplaceablePayload([string]$AppRoot) {
    $files=@('TailNova.exe','bin\tailnova.exe','core\tailscale.exe','core\tailscaled.exe','core\wintun.dll')
    $until=[DateTime]::UtcNow.AddSeconds(5)
    do {
        $ok=$true
        foreach($name in $files) {
            $path=Join-Path $AppRoot $name
            if (![IO.File]::Exists($path)) {continue}
            try {$f=[IO.File]::Open($path,'Open','ReadWrite','None'); $f.Dispose()}
            catch [IO.IOException] {$ok=$false;break}
        }
        if ($ok) {return}
        Start-Sleep -Milliseconds 200
    } while ([DateTime]::UtcNow -lt $until)
    throw 'TN_BUSY'
}
