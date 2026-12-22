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
function Stop-TailNovaClients([string]$AppRoot) {
    $gui=Join-Path $AppRoot 'TailNova.exe';$launcher=Join-Path $AppRoot 'bin\tailnova.exe'
    $image=Join-Path $AppRoot 'core\tailscale.exe'
    $session=(Get-Process -Id $PID).SessionId
    $clients=Get-TailNovaClients
    # Signal only this session's verified, installed TailNova receiver. No process
    # image is executed by the elevated installer to close a user's application.
    if (@($clients | Where-Object {$_.ExecutablePath -eq $gui -and $_.SessionId -eq $session -and $_.CommandLine -match '(?i)\s"?--receive"?\s*$'}).Count) {
        try {
            $event=[Threading.EventWaitHandle]::OpenExisting('Local\TailNova.Clipboard.Stop',[Security.AccessControl.EventWaitHandleRights]::Modify)
            try {[void]$event.Set()} finally {$event.Dispose()}
        } catch [Threading.WaitHandleCannotBeOpenedException] {}
    }
    $until=[DateTime]::UtcNow.AddSeconds(5)
    do {
        $busy=$false;$app=$false
        foreach($item in (Get-TailNovaClients)) {
            if ($item.ExecutablePath -notin @($image,$gui,$launcher)) {continue}
            if (Test-AbandonedCollector $item $image) {
                $p=Get-Process -Id $item.ProcessId -ErrorAction SilentlyContinue
                if (!$p) {continue}
                try {
                    # Pin a process handle, then compare image + creation time again.
                    # Never kill a reused PID, another installation, or a manual command.
                    $null=$p.Handle
                    if (!$p.HasExited -and $p.Path -eq $image -and $item.CreationDate -and
                        [Math]::Abs(($p.StartTime-$item.CreationDate).TotalMilliseconds) -lt 2) {
                        $p.Kill();[void]$p.WaitForExit(3000)
                    }
                } catch [InvalidOperationException] {if (!$p.HasExited) {throw}} finally {$p.Dispose()}
            } else {
                $busy=$true
                if ($item.ExecutablePath -eq $gui) {$app=$true}
            }
        }
        if (!$busy) {return}
        Start-Sleep -Milliseconds 200
    } while ([DateTime]::UtcNow -lt $until)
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
