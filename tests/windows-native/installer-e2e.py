"""Installer E2E against a real official Tailscale service, with isolated destinations.

Developer fixture, not a release option: service operations are replaced with fixture results, and machine-wide directories, shortcuts, and registry writes
go to private test locations. Requires the standard official Windows install.
"""
import ctypes
import json
from pathlib import Path
import shutil
import subprocess as sp
import sys
import tempfile
import uuid
import winreg

ROOT=Path(__file__).resolve().parents[2]
SRC=ROOT/'desktop/windows'
sys.path.insert(0,str(ROOT))
from tools.desktop.core import prepare, digest
from tools.desktop.updater import prepare as prepare_updater

def state():
    cmd="Get-CimInstance Win32_Service -Filter \"Name='Tailscale'\" | Select-Object PathName,DisplayName,StartMode,State,ProcessId | ConvertTo-Json -Compress"
    out=sp.check_output(['powershell.exe','-NoProfile','-NonInteractive','-Command',cmd],text=True).strip()
    return json.loads(out) if out else None
def main():
    original=state()
    # A previously installed private core is also a valid fixture host. Never
    # issue any real service command when exercising the test installer.
    dedicated=sp.check_output(['powershell.exe','-NoProfile','-Command',"Get-CimInstance Win32_Service -Filter \"Name='TailNovaCore'\" | Select-Object -ExpandProperty State"],text=True).strip()
    guest,native=ctypes.c_ushort(),ctypes.c_ushort()
    if not ctypes.windll.kernel32.IsWow64Process2(ctypes.c_void_p(-1),ctypes.byref(guest),ctypes.byref(native)):
        raise OSError('Cannot read native architecture')
    arch={0x8664:"amd64",0xaa64:"arm64"}[native.value]
    seed=prepare('windows',arch)
    key=r'Software\TailNovaInstallerTests'+'\\'+uuid.uuid4().hex
    tmpbase=ROOT/'build'
    with tempfile.TemporaryDirectory(prefix='windows-setup-',dir=tmpbase) as temp:
        t=Path(temp)
        install=t/'installed'
        (t/'programs').mkdir(); (t/'desktop').mkdir()
        nsi=(SRC/'package.nsi').read_text('utf-8')
        for old,new,expected in [
                ('RequestExecutionLevel admin','RequestExecutionLevel user',1),
                ('SetCompressor /SOLID lzma','SetCompressor zlib',1),
                ('"$PROGRAMFILES64\\TailNova"',f'"{install}"',2),
                ('$SMPROGRAMS',str(t/'programs'),2),
                ('Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\TailNova',key,1),
                ('$DESKTOP',str(t/'desktop'),4),
                (' HKLM ',' HKCU ',10)]:
            # Abort before compiling if release destinations have changed.
            count=nsi.count(old)
            assert count==expected,(old,count,expected)
            nsi=nsi.replace(old,new)
        assert ' HKLM ' not in nsi and '$SMPROGRAMS' not in nsi and '$PROGRAMFILES' not in nsi and '$DESKTOP' not in nsi
        # Record desktop requests only. No fixture may pin an app, open a user's
        # Explorer or launch a receiver. Both shell outcomes enter the real Finish page.
        result=sys.argv[4] if len(sys.argv)>4 else 'unconfirmed'
        assert result in ('pinned','unconfirmed')
        action_marker=t/'desktop-action'
        launches=[l for l in nsi.splitlines() if l.lstrip().startswith(('Exec ','ExecWait '))]
        assert len(launches)==2  # no setup-reveal / automatic folder-opening path
        flags=set()
        for line in launches:
            flag=line.split('--setup-')[1].split("'")[0]
            assert flag in ('open','pin') and (('ExecWait' in line)==(flag=='pin'))
            flags.add(flag)
            replacement=f'    FileOpen $0 "{action_marker}" a\n    FileSeek $0 0 END\n    FileWrite $0 "{flag}|"\n    FileClose $0'
            if flag=='pin':replacement+='\n    ClearErrors\n    StrCpy $0 '+('0' if result=='pinned' else '1')
            nsi=nsi.replace(line,replacement)
        assert flags=={'open','pin'}
        shutil.copy2(SRC/'start-shortcuts.ps1',t/'start-shortcuts.ps1')
        (t/'package.nsi').write_text(nsi,'utf-8')
        shutil.copy2(SRC/'update-service.ps1',t/'update-service.ps1')
        shutil.copy2(SRC/'tailnova.ico',t/'tailnova.ico')
        for name in ('cli-path.ps1','install-clients.ps1','install-transaction.ps1','registry-cleanup.ps1'):
            shutil.copy2(SRC/name,t/name)
        shutil.copy2(SRC/'installer-strings.nsh',t/'installer-strings.nsh')
        # Only the package's real transactional file operations run. The fixture
        # helper has no SCM/registry implementation and receives a fixed test root.
        isolated = r"""
param([string]$Action,[string]$Payload)
$ErrorActionPreference='Stop'
. "$PSScriptRoot\install-transaction.ps1"
$root='@ROOT@'
function Get-SetupServiceState($r) {return @{Owned=$false;Running=$false;Mode=''}}
function Stop-SetupForRollback($r,$s) {}
function Resume-SetupService($s) {}
function Invoke-TailNovaCore($op) {
    if ($op -notin 'Prepare','Start','Remove') {throw "Unexpected internal operation: $op"}
}
$publish=(Get-Command Publish-SetupFile).ScriptBlock
function Publish-SetupFile($src,$dst,$bak) {
    if (([IO.File]::Exists((Join-Path $root 'fixture.fail'))) -and $dst -eq (Join-Path $root 'core\tailscaled.exe')) {throw 'fixture write failure'}
    & $publish $src $dst $bak
}
try {
    switch ($Action) {
        'Probe' {[Console]::Out.Write('OfficialRunning')}
        'Install' {Invoke-SetupTransaction $root $Payload}
        'Remove' {$null=Invoke-SetupRemoval $root}
        'AddCli' {}
        'RemoveCli' {}
        'CleanRegistration' {}
        default {throw "Unexpected installer operation: $Action"}
    }
    exit 0
} catch {[Console]::Error.WriteLine($_.Exception.Message);exit 1}
"""
        (t/'core-service.ps1').write_text(isolated.replace('@ROOT@',str(install).replace("'","''")),'utf-8')
        setup=t/'fixture.exe'
        gui=ROOT/('build/native-arm64' if arch=='arm64' else 'build/native')/'TailNova.exe'
        def compile_fixture(target,file):
            # Dedicated test destinations and no SCM calls, including if the
            # wrong-architecture check regresses. Use the same native guard
            # as production; the rejected fixture never executes its payload.
            sp.run(['makensis','/V2',f'/DTARGET_ARCH={target}',f'/DGUI={gui}',f'/DSEED={seed}',f'/DUPDATER={prepare_updater("windows",arch)}',f'/DOUTPUT={file}','/DVERSION=1.0.0',t/'package.nsi'],check=True)
        wrong=t/'wrong-machine.exe'
        compile_fixture('amd64' if arch=='arm64' else 'arm64',wrong)
        rejected=sp.run([wrong,'/S'],timeout=40)
        assert rejected.returncode==1 and not install.exists(), 'wrong-architecture installer did not reject before install'
        print('PASS: opposite-architecture installer stopped before copying files')
        compile_fixture(arch,setup)
        def silent_install(): sp.run([setup,'/S'],check=True,timeout=120)
        try:
            mode=sys.argv[2] if len(sys.argv)>2 else 'pin'
            assert mode in ('none','pin','desktop','both')
            finish=sys.argv[3] if len(sys.argv)>3 else 'open'
            assert finish in ('open','close','x')
            if len(sys.argv)>1:
                # An optional UI driver exercises Welcome -> Install -> Finish.
                capture = ROOT/'build/diagnostics/screenshots/windows/windows-setup-fixture.png'
                capture.parent.mkdir(parents=True,exist_ok=True)
                sp.run([sys.executable,sys.argv[1],setup,capture,mode,finish,result],check=True,timeout=130)
            else: silent_install()
            assert digest(install/'TailNova.exe')==digest(gui)
            for p in seed.iterdir():
                if p.is_file(): assert digest((install/'core'/p.name))==digest(p)
            with winreg.OpenKey(winreg.HKEY_CURRENT_USER,key) as k:
                assert winreg.QueryValueEx(k,'InstallLocation')[0]==str(install)
            pin_test=len(sys.argv)>1 and mode in ('pin','both')
            chose_desktop=len(sys.argv)>1 and mode in ('desktop','both')
            open_test=len(sys.argv)>1 and finish=='open'
            expected=''.join(s+'|' for s,on in [('pin',pin_test),('open',open_test)] if on)
            assert action_marker.exists()==bool(expected), (expected,action_marker.exists())
            if expected:
                assert action_marker.read_text()==expected
                action_marker.unlink()
            assert (t/'programs/TailNova.lnk').is_file()
            assert (t/'desktop/TailNova.lnk').is_file()==chose_desktop
            cli=install/'bin/tailnova.exe'
            for flags,expected in [(['update','--help'],b'--check'),(['up','--help'],b'tailnova up'),(['status','--help'],b'--json'),(['version'],str(json.loads((seed/'seed.json').read_text())['lock']['version']).encode())]:
                q=sp.run([cli,*flags],capture_output=True,timeout=10)
                assert q.returncode==0 and expected in q.stdout+q.stderr,(flags,q.returncode)
            # The official daemon is running, but our dedicated service is
            # intentionally absent in this fixture. Success would be a leak.
            if not dedicated:
                proc=sp.run([install/'bin/tailnova.exe','version','--daemon'],capture_output=True,timeout=18)
                assert proc.returncode != 0, 'bundled CLI unexpectedly reached a service'
                assert b'tailnova' in proc.stderr.lower(), 'expected private pipe diagnostic'
                print('PASS: bundled CLI refuses to use the running official daemon')
            expected_entries=['TailNova.lnk']
            assert sorted(x.name for x in (t/'programs').iterdir())==expected_entries
            retarget=chose_desktop and len(sys.argv)>5 and sys.argv[5]=='retarget'
            desktop_link=t/'desktop/TailNova.lnk'
            if retarget:
                import win32com.client
                link=win32com.client.Dispatch('WScript.Shell').CreateShortcut(str(desktop_link))
                link.TargetPath=str(gui);link.Arguments='--check';link.Save()
                del link
                original_link=desktop_link.read_bytes()
            # Exercise a failed repair through the actual NSIS entry point. Use a
            # distinct prior GUI so falling forward cannot masquerade as rollback.
            previous=b'fixture previous GUI image'
            (install/'TailNova.exe').write_bytes(previous)
            sentinel=install/'fixture.fail';sentinel.touch()
            try:
                failed=sp.run([setup,'/S'],timeout=120)
                assert failed.returncode!=0, 'copy failure reported success'
                assert (install/'TailNova.exe').read_bytes()==previous, 'failed repair overwrote prior payload'
                assert not (install/'.install-transaction').exists()
                assert state()==original
            finally: sentinel.unlink()
            silent_install()
            assert digest(install/'TailNova.exe')==digest(gui)
            if retarget:assert desktop_link.read_bytes()==original_link, "repaired over user-edited shortcut"
            assert not action_marker.exists(), "silent repair must not open a GUI or change pins"
            assert (t/'desktop/TailNova.lnk').is_file()==chose_desktop
            assert state()==original,'official service changed during install or upgrade'
            sp.run([sys.executable,str(Path(__file__).with_name('installer-icons.py')),setup,install/'Uninstall.exe'],check=True,timeout=25)
            sp.run([install/'Uninstall.exe','/S','_?='+str(install)],check=True,timeout=60)
            assert not (install/'TailNova.exe').exists() and not (install/'core').exists() and not (install/'bin').exists()
            assert not list((t/'programs').iterdir())
            if retarget:assert desktop_link.read_bytes()==original_link, "removed user-edited shortcut"
            else:assert not desktop_link.exists()
            try:
                k=winreg.OpenKey(winreg.HKEY_CURRENT_USER,key)
            except FileNotFoundError: pass
            else: k.Close();raise AssertionError('uninstall entry remains')
            assert state()==original,'official service changed during uninstall'
        finally:
            try: winreg.DeleteKey(winreg.HKEY_CURRENT_USER,key)
            except FileNotFoundError: pass
    print('PASS: actual official service; isolated wizard install, repair and uninstall; unchanged official PID, startup and image path')

if __name__=='__main__': main()
