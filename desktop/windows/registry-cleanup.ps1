# Delete only TailNova-owned registration. Never enumerate other users' settings,
# delete upstream Tailscale, or remove downloaded files or network identities.
function Remove-EmptyTailNovaKey([Microsoft.Win32.RegistryKey]$Base,[string]$Name) {
    $k=$Base.OpenSubKey($Name)
    if (!$k) {return}
    try {$empty=(!$k.SubKeyCount -and !$k.ValueCount)} finally {$k.Dispose()}
    if ($empty) {$Base.DeleteSubKey($Name,$false)}
}
function Clear-TailNovaRegistration([Microsoft.Win32.RegistryKey]$Machine,[Microsoft.Win32.RegistryKey]$User,[string]$AppRoot) {
    $run=$User.OpenSubKey('Software\Microsoft\Windows\CurrentVersion\Run',$true)
    if ($run) {
        try {
            $value=$run.GetValue('TailNova Clipboard',$null,[Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames)
            if ($value -is [string] -and $value -ieq ('"'+(Join-Path $AppRoot 'TailNova.exe')+'" --receive')) {
                $run.DeleteValue('TailNova Clipboard',$false)
            }
        } finally {$run.Dispose()}
    }
    $prefs=$User.OpenSubKey('Software\TailNova\Clipboard',$true)
    if ($prefs) {
        try {
            foreach($name in 'sendHotKey','selectedPeers','sendMode','receiveDir') {$prefs.DeleteValue($name,$false)}
            foreach($name in $prefs.GetValueNames()) {
                if ($name -cmatch '^receive-[1-9][0-9]{0,19}:[A-Za-z0-9_-]{1,96}$') {$prefs.DeleteValue($name,$false)}
            }
        }
        finally {$prefs.Dispose()}
    }
    Remove-EmptyTailNovaKey $User 'Software\TailNova\Clipboard'
    Remove-EmptyTailNovaKey $User 'Software\TailNova'
    # CoreSwitch is removed by service restoration, not by uninstalling settings.
    Remove-EmptyTailNovaKey $Machine 'Software\TailNova'
}
function Clear-TailNovaDesktopRegistration([string]$AppRoot) {
    $view=[Microsoft.Win32.RegistryView]::Registry64
    $machine=[Microsoft.Win32.RegistryKey]::OpenBaseKey('LocalMachine',$view)
    $users=[Microsoft.Win32.RegistryKey]::OpenBaseKey('Users',$view);$user=$null
    try {
        $self=[Security.Principal.WindowsIdentity]::GetCurrent().User.Value
        $sid=$self
        $session=(Get-Process -Id $PID).SessionId
        if ($session -gt 0) {
            # With over-the-shoulder UAC the interactive desktop is not HKCU.
            $explorer=Get-CimInstance Win32_Process -Filter ("Name='explorer.exe' AND SessionId="+[int]$session) |
              Where-Object {$_.ExecutablePath -eq (Join-Path $env:WINDIR 'explorer.exe')} | Select-Object -First 1
            if ($explorer) {
                $who=Invoke-CimMethod -InputObject $explorer -MethodName GetOwnerSid
                if ($who.ReturnValue -ne 0 -or !$who.Sid) {throw 'Cannot identify interactive desktop account.'}
                $sid=([Security.Principal.SecurityIdentifier]$who.Sid).Value
            }
        }
        $user=$users.OpenSubKey($sid,$true)
        if (!$user) {throw 'Cannot open the active desktop account registry.'}
        Clear-TailNovaRegistration $machine $user $AppRoot
    } finally {if($user){$user.Dispose()};$users.Dispose();$machine.Dispose()}
}
