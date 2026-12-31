"""Installer E2E against a real official Tailscale service, with isolated destinations.

Developer fixture, not a release option: service operations are replaced with fixture results, and machine-wide directories, shortcuts, and registry writes
go to private test locations. Requires the standard official Windows install.
"""
import argparse
import ctypes
import json
from pathlib import Path
import shutil
import subprocess as sp
import sys
import uuid
import winreg

from support import ROOT, diagnostic_directory, require_dedicated
SRC=ROOT/'desktop/windows'
sys.path.insert(0,str(ROOT))
from tools.desktop.core import prepare, digest
from tools.desktop.updater import prepare as prepare_updater

def state():
    cmd="Get-CimInstance Win32_Service -Filter \"Name='Tailscale'\" | Select-Object PathName,DisplayName,StartMode,State,ProcessId | ConvertTo-Json -Compress"
    out=sp.check_output(['powershell.exe','-NoProfile','-NonInteractive','-Command',cmd],text=True).strip()
    return json.loads(out) if out else None
def main():
    require_dedicated()
    argparse.ArgumentParser(description=__doc__).parse_args()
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
    with diagnostic_directory('windows-setup-') as t:
        install=t/'installed'
        (t/'programs').mkdir(); (t/'desktop').mkdir()
        nsi=(SRC/'package.nsi').read_text('utf-8')
        for old,new,expected in [
                ('RequestExecutionLevel admin','RequestExecutionLevel user',1),
                ('SetCompressor /SOLID lzma','SetCompressor zlib',1),
                ('"$PROGRAMFILES64\\TailNova"',f'"{install}"',4),
                ('$SMPROGRAMS',str(t/'programs'),3),
                ('Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\TailNova',key,1),
                ('$DESKTOP',str(t/'desktop'),4),
                (' HKLM ',' HKCU ',14)]:
            # Abort before compiling if release destinations have changed.
            count=nsi.count(old)
            assert count==expected,(old,count,expected)
            nsi=nsi.replace(old,new)
        assert ' HKLM ' not in nsi and '$SMPROGRAMS' not in nsi and '$PROGRAMFILES' not in nsi and '$DESKTOP' not in nsi
        # Never run real Shell pin/open actions, even if silent setup regresses.
        action_marker=t/'desktop-action'
        launches=[l for l in nsi.splitlines() if l.lstrip().startswith(('Exec ','ExecWait '))]
        assert len(launches)==2  # no setup-reveal / automatic folder-opening path
        flags=set()
        for line in launches:
            flag=line.split('--setup-')[1].split("'")[0]
            assert flag in ('open','pin') and (('ExecWait' in line)==(flag=='pin'))
            flags.add(flag)
            replacement=f'    FileOpen $0 "{action_marker}" a\n    FileSeek $0 0 END\n    FileWrite $0 "{flag}|"\n    FileClose $0'
            if flag=='pin':replacement+='\n    ClearErrors\n    StrCpy $0 1'
            nsi=nsi.replace(line,replacement)
        assert flags=={'open','pin'}
        shutil.copy2(SRC/'start-shortcuts.ps1',t/'start-shortcuts.ps1')
        (t/'package.nsi').write_text(nsi,'utf-8')
        shutil.copy2(SRC/'tailnova.ico',t/'tailnova.ico')
        for name in ('cli-path.ps1','install-clients.ps1','install-windows.ps1','install-transaction.ps1','registry-cleanup.ps1'):
            shutil.copy2(SRC/name,t/name)
        shutil.copy2(SRC/'installer-strings.nsh',t/'installer-strings.nsh')
        # Only the package's real transactional file operations run. The fixture
        # helper has no SCM/registry implementation and receives a fixed test root.
        isolated = r"""
param([string]$Action,[string]$Payload)
$ErrorActionPreference='Stop'
. "$PSScriptRoot\install-transaction.ps1"
. "$PSScriptRoot\install-clients.ps1"
$root='@ROOT@'
function Get-SetupServiceState($r) {return @{Owned=$false;Running=$false;Mode=''}}
function Stop-SetupForRollback($r,$s) {}
function Resume-SetupService($s) {}
function Invoke-TailNovaCore($op) {
    if ($op -eq 'Start') {return '@SERVICE@'}
    if ($op -in 'Prepare','Remove') {Stop-TailNovaClients $root; Test-ReplaceablePayload $root}
    if ($op -notin 'Prepare','Start','Remove') {throw "Unexpected internal operation: $op"}
}
$publish=(Get-Command Publish-SetupFile).ScriptBlock
function Publish-SetupFile($src,$dst,$bak) {
    if (([IO.File]::Exists((Join-Path $root 'fixture.fail'))) -and $dst -eq (Join-Path $root 'core\tailscaled.exe')) {throw 'fixture write failure'}
    & $publish $src $dst $bak
}
try {
    switch ($Action) {
        'Install' {[Console]::Out.Write([string](Invoke-SetupTransaction $root $Payload))}
        'Remove' {$null=Invoke-SetupRemoval $root}
        'AddCli' {}
        'RemoveCli' {}
        'CleanRegistration' {}
        default {throw "Unexpected installer operation: $Action"}
    }
    exit 0
} catch {[Console]::Error.WriteLine($_.Exception.Message);exit 1}
"""
        (t/'core-service.ps1').write_text(isolated.replace('@ROOT@',str(install).replace("'","''")).replace('@SERVICE@','ConflictStopped'),'utf-8')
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
        def with_running_clients(operation,headless=False):
            # Put one tiny window-only image in the fixture installation, not in
            # Program Files. The real NSIS entry point must release its image lock.
            import time
            fake=t/'window-fixture.exe'
            if not fake.exists():
                sp.run(['c++','-Os','-static','-municode','-mwindows',Path(__file__).with_name('installer-client.cpp'),'-o',fake],check=True)
            shutil.copy2(fake,install/'TailNova.exe')
            for root in (install,t/'unrelated'):
                root.mkdir(exist_ok=True)
                for marker in ('settings.ready','receiver.ready','headless.ready','settings.closed','modal.closed','receiver.closed','headless.mode'):
                    (root/marker).unlink(missing_ok=True)
            foreign=t/'unrelated/TailNova.exe';shutil.copy2(fake,foreign)
            if headless:(install/'headless.mode').touch()
            procs=[]
            try:
                for image,flag,ready in [(foreign,'--menu','settings.ready'),
                                         (install/'TailNova.exe','--menu','headless.ready' if headless else 'settings.ready'),
                                         (install/'TailNova.exe','--receive','receiver.ready')]:
                    p=sp.Popen([image,flag]);procs.append(p)
                    deadline=time.monotonic()+8
                    while not (image.parent/ready).exists() and p.poll() is None and time.monotonic()<deadline:time.sleep(.05)
                    assert (image.parent/ready).exists(),(flag,p.poll())
                operation()
                assert procs[0].poll() is None,'closed an unrelated same-named executable'
                closed=procs[1].wait(timeout=3)
                if not headless:assert closed==0,'settings did not exit gracefully'
                assert procs[2].wait(timeout=2)==0 and (install/'receiver.closed').is_file()
                if not headless:assert (install/'settings.closed').is_file() and (install/'modal.closed').is_file()
            finally:
                for p in procs:
                    if p.poll() is None:p.terminate()
                    p.wait(timeout=5)
                for root in (install,t/'unrelated'):
                    for marker in ('settings.ready','receiver.ready','headless.ready','settings.closed','modal.closed','receiver.closed','headless.mode'):
                        (root/marker).unlink(missing_ok=True)
        def silent_install(): sp.run([setup,'/S'],check=True,timeout=120)
        try:
            silent_install()
            assert digest(install/'TailNova.exe')==digest(gui)
            for p in seed.iterdir():
                if p.is_file(): assert digest((install/'core'/p.name))==digest(p)
            with winreg.OpenKey(winreg.HKEY_CURRENT_USER,key) as k:
                assert winreg.QueryValueEx(k,'InstallLocation')[0]==str(install)
            assert not action_marker.exists()
            assert not list((t/'programs').iterdir()) and not list((t/'desktop').iterdir())
            cli=install/'bin/tailnova.exe'
            for flags,expected in [(['update','--help'],b'--check'),(['up','--help'],b'tailnova up'),(['status','--help'],b'--json'),(['version'],str(json.loads((seed/'seed.json').read_text())['lock']['version']).encode())]:
                q=sp.run([cli,*flags],capture_output=True,timeout=10)
                assert q.returncode==0 and expected in q.stdout+q.stderr,(flags,q.returncode)
            # With the bundled daemon absent, the public CLI must fail rather
            # than reporting the official service's identity.
            if original and original['State']=='Running' and (not dedicated or dedicated=='Stopped'):
                assert sp.run([cli,'status','--json'],capture_output=True,timeout=15).returncode!=0
                assert sp.run([install/'core/tailscale.exe','version','--daemon'],capture_output=True,timeout=18).returncode!=0
                print('PASS: public CLI does not fall back to official service')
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
            with_running_clients(silent_install)
            print('PASS: upgrade gracefully closed settings, its modal and the receiver; same-named unrelated app stayed open')
            assert digest(install/'TailNova.exe')==digest(gui)
            assert not action_marker.exists(), "silent repair must not open a GUI or change pins"
            assert not list((t/'programs').iterdir()) and not list((t/'desktop').iterdir())
            assert state()==original,'official service changed during install or upgrade'
            with_running_clients(lambda: sp.run([install/'Uninstall.exe','/S','_?='+str(install)],check=True,timeout=90),headless=True)
            print('PASS: uninstall reaped the verified headless remnant and closed receiver; same-named unrelated app stayed open')
            assert not (install/'TailNova.exe').exists() and not (install/'core').exists() and not (install/'bin').exists()
            assert not list((t/'programs').iterdir())
            assert not list((t/'desktop').iterdir())
            try:
                k=winreg.OpenKey(winreg.HKEY_CURRENT_USER,key)
            except FileNotFoundError: pass
            else: k.Close();raise AssertionError('uninstall entry remains')
            assert state()==original,'official service changed during uninstall'
        finally:
            try: winreg.DeleteKey(winreg.HKEY_CURRENT_USER,key)
            except FileNotFoundError: pass
    print('PASS: actual official service; isolated silent install, repair and uninstall; unchanged official PID, startup and image path')

if __name__=='__main__': main()
