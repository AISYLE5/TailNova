# Isolated hives, no real TailNova or Windows registration is modified.
$ErrorActionPreference='Stop'
. "$PSScriptRoot\..\..\..\desktop\windows\registry-cleanup.ps1"
$base=[Microsoft.Win32.Registry]::CurrentUser
$ref='Software\TailNovaInstallerTests\'+[guid]::NewGuid().ToString('N')
$fixture=$base.CreateSubKey($ref);$m=$fixture.CreateSubKey('Machine');$u=$fixture.CreateSubKey('User')
$root='C:\Program Files\TailNova';$run='Software\Microsoft\Windows\CurrentVersion\Run'
function Put($b,$key,$name,$value){$k=$b.CreateSubKey($key);try{$k.SetValue($name,$value)}finally{$k.Dispose()}}
function Exists($b,$key){$k=$b.OpenSubKey($key);if($k){$k.Dispose();return $true};return $false}
function Value($b,$key,$name){$k=$b.OpenSubKey($key);if($k){try{return $k.GetValue($name)}finally{$k.Dispose()}}}
try {
    $m.CreateSubKey('Software\TailNova').Dispose()
    foreach($n in 'sendHotKey','receiveDir','selectedPeers','sendMode'){Put $u 'Software\TailNova\Clipboard' $n 'fixture'}
    Put $u $run 'TailNova Clipboard' ('"'+$root+'\TailNova.exe" --receive')
    Put $u $run 'unrelated fixture' 'keep'
    Clear-TailNovaRegistration $m $u $root
    if((Exists $m 'Software\TailNova') -or (Exists $u 'Software\TailNova') -or (Value $u $run 'TailNova Clipboard') -or (Value $u $run 'unrelated fixture') -ne 'keep'){throw 'registration cleanup failed'}
    Put $u $run 'TailNova Clipboard' 'other-program'
    Put $u 'Software\TailNova\Clipboard' 'Unrelated' 'keep'
    Put $m 'Software\TailNova\CoreSwitch' 'Prior' 'must-restore-first'
    Clear-TailNovaRegistration $m $u $root
    if((Value $u $run 'TailNova Clipboard') -ne 'other-program' -or (Value $u 'Software\TailNova\Clipboard' 'Unrelated') -ne 'keep' -or (Value $m 'Software\TailNova\CoreSwitch' 'Prior') -ne 'must-restore-first'){throw 'foreign registration was removed'}
    'PASS: owned registration and empty roots removed; unrelated values and pending service restore preserved'
} finally {$m.Dispose();$u.Dispose();$fixture.Dispose();$base.DeleteSubKeyTree($ref)}
