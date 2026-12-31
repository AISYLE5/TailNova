# Verify the production PATH editor in an isolated HKCU registry fixture;
# never open or modify the real environment key.
$ErrorActionPreference='Stop'
. "$PSScriptRoot\..\..\..\desktop\windows\cli-path.ps1"
$root=[Microsoft.Win32.Registry]::CurrentUser
$id='Software\TailNovaCliPathTests\'+[guid]::NewGuid().ToString('N')
$test=$root.CreateSubKey($id)
$e=$test.CreateSubKey('Environment')
$o=$test.CreateSubKey('Owner')
$bin=Join-Path ([Environment]::GetFolderPath('ProgramFiles')) 'TailNova\bin'
$kind=[Microsoft.Win32.RegistryValueKind]::ExpandString
function Raw {$e.GetValue('Path',$null,[Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames)}
function Same($a,$b) {if ([string]$a -cne [string]$b) {throw "Expected '$b', got '$a'"}}
try {
    $seed='%SYSTEMROOT%\system32;C:\Example With Spaces;;'
    $e.SetValue('Path',$seed,$kind)
    Update-TailNovaCliPath AddCli $e $o $bin
    Same (Raw) ($seed+';'+$bin)
    Same $e.GetValueKind('Path') 'ExpandString'
    Update-TailNovaCliPath AddCli $e $o $bin
    Same (Raw) ($seed+';'+$bin)
    Update-TailNovaCliPath RemoveCli $e $o $bin
    Same (Raw) $seed
    $prior=$seed+';"%ProgramFiles%\TailNova\bin\"'
    $e.SetValue('Path',$prior,$kind)
    Update-TailNovaCliPath AddCli $e $o $bin
    Update-TailNovaCliPath RemoveCli $e $o $bin
    Same (Raw) $prior
    if ($null -ne $o.GetValue('TailNovaCliPath',$null)) {throw 'unexpected installer ownership mark'}
    'PASS: PATH registration, idempotence, uninstall, ownership and unexpanded environment variables'
} finally {
    $e.Dispose();$o.Dispose();$test.Dispose()
    $root.DeleteSubKeyTree($id)
}
