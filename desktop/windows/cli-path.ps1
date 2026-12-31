# Add only TailNova's CLI directory. Do not expand, truncate or de-duplicate the
# rest of PATH. Never remove a pre-existing entry that the installer did not add.
function Update-TailNovaCliPath($Mode,[Microsoft.Win32.RegistryKey]$EnvironmentKey,[Microsoft.Win32.RegistryKey]$OwnerKey,[string]$Bin) {
    $raw=$EnvironmentKey.GetValue('Path',$null,[Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames)
    $kind=if ($null -eq $raw) {[Microsoft.Win32.RegistryValueKind]::ExpandString} else {$EnvironmentKey.GetValueKind('Path')}
    if ($kind -notin [Microsoft.Win32.RegistryValueKind]::ExpandString,[Microsoft.Win32.RegistryValueKind]::String) { throw 'Unsupported registry type for PATH.' }
    $parts=[Collections.Generic.List[string]]::new()
    if (![string]::IsNullOrEmpty($raw)) { $parts.AddRange([string[]]$raw.Split(';')) }
    $found=-1
    for ($i=0;$i -lt $parts.Count;$i++) {
        $item=[Environment]::ExpandEnvironmentVariables($parts[$i].Trim().Trim('"')).TrimEnd('\')
        if ($item -eq $Bin) { $found=$i }
    }
    if ($Mode -eq 'AddCli') {
        if ($found -ge 0) { return }
        # Preserve every pre-existing segment, even empty or duplicate segments.
        $parts.Add($Bin)
        $EnvironmentKey.SetValue('Path',($parts -join ';'),$kind)
        $OwnerKey.SetValue('TailNovaCliPath',$Bin,[Microsoft.Win32.RegistryValueKind]::String)
    } elseif ($Mode -eq 'RemoveCli') {
        if ($OwnerKey.GetValue('TailNovaCliPath','') -ne $Bin) { return }
        if ($found -ge 0) {
            $parts.RemoveAt($found)
            $EnvironmentKey.SetValue('Path',($parts -join ';'),$kind)
        }
        $OwnerKey.DeleteValue('TailNovaCliPath',$false)
    } else { throw 'Unexpected CLI PATH action.' }
}
function Edit-TailNovaMachinePath($Mode,$Bin) {
    $machine=[Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::LocalMachine,[Microsoft.Win32.RegistryView]::Registry64)
    $envKey=$null;$owner=$null
    try {
        $envKey=$machine.OpenSubKey('SYSTEM\CurrentControlSet\Control\Session Manager\Environment',$true)
        $owner=$machine.OpenSubKey('SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\TailNova',$true)
        if (!$owner -and $Mode -eq 'RemoveCli') {return}
        if (!$envKey -or !$owner) {throw 'Could not open the CLI environment configuration.'}
        Update-TailNovaCliPath $Mode $envKey $owner $Bin
    } finally {
        if ($owner) {$owner.Dispose()}; if ($envKey) {$envKey.Dispose()}; $machine.Dispose()
    }
}
