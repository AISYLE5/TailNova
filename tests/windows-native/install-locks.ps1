# Padlocked-file and orphan regression. Only temporary, exact fixture paths.
$ErrorActionPreference='Stop'
. "$PSScriptRoot\..\..\desktop\windows\install-clients.ps1"
$t=Join-Path ([IO.Path]::GetTempPath()) ('tailnova-lock-test-'+[guid]::NewGuid().ToString('N'))
$core=Join-Path $t 'core';$image=Join-Path $core 'tailscale.exe'
$children=@()
try {
    [IO.Directory]::CreateDirectory($core)|Out-Null
    Add-Type -OutputAssembly $image -OutputType ConsoleApplication -TypeDefinition @'
using System;
using System.Diagnostics;
using System.Reflection;
using System.Threading;
class Fixture {
    static int Main(string[] a) {
        if (a.Length==1 && a[0]=="--orphan") {
            var info=new ProcessStartInfo(Assembly.GetExecutingAssembly().Location,"file get --conflict=rename --loop fixture");
            info.UseShellExecute=false;info.CreateNoWindow=true;
            // The spawned process must not inherit the parent's redirected output.
            info.RedirectStandardOutput=true;info.RedirectStandardError=true;
            using(var p=Process.Start(info)){ Console.WriteLine(p.Id); }
            return 0;
        }
        Thread.Sleep(20000);
        return 0;
    }
}
'@
    $si=New-Object Diagnostics.ProcessStartInfo($image,'--orphan')
    $si.UseShellExecute=$false;$si.CreateNoWindow=$true;$si.RedirectStandardOutput=$true
    $wrapper=[Diagnostics.Process]::Start($si)
    try {$id=[int]$wrapper.StandardOutput.ReadLine();if(!$wrapper.WaitForExit(3000)){throw 'fixture wrapper did not exit'}}
    finally {$wrapper.Dispose()}
    $orphan=Get-Process -Id $id -ErrorAction Stop;$children+=$orphan
    Stop-TailNovaClients $t
    if (!$orphan.WaitForExit(3000)) {throw 'private orphan not released'}
    Test-ReplaceablePayload $t
    $manual=Start-Process -FilePath $image -ArgumentList 'version' -PassThru -WindowStyle Hidden
    $children+=$manual
    try {Stop-TailNovaClients $t;throw 'expected busy manual command'}
    catch {if($_.Exception.Message -ne 'TN_BUSY'){throw}}
    if ($manual.HasExited){throw 'manual CLI was terminated'}
    $manual.Kill();$manual.WaitForExit()
    $f=[IO.File]::Open($image,'Open','Read','None')
    try {
        try {Test-ReplaceablePayload $t;throw 'expected exclusive lock refusal'}
        catch {if($_.Exception.Message -ne 'TN_BUSY'){throw}}
    } finally {$f.Dispose()}
    Test-ReplaceablePayload $t
    Write-Output 'PASS: exact abandoned collector cleaned, live manual CLI retained, exclusive lock rejected before writing'
} finally {
    foreach($p in $children){if(!$p.HasExited -and $p.Path -eq $image){$p.Kill();$p.WaitForExit()};$p.Dispose()}
    if ([IO.File]::Exists($image)){[IO.File]::Delete($image)}
    if ([IO.Directory]::Exists($core)){[IO.Directory]::Delete($core)}
    if ([IO.Directory]::Exists($t)){[IO.Directory]::Delete($t)}
}
