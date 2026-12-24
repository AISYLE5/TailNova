"""Installer E2E against a real official Tailscale service, with isolated destinations.

Developer fixture, not a release option: service operations are replaced with fixture results, and machine-wide directories, shortcuts, and registry writes
go to private test locations. Requires the standard official Windows install.
"""
import argparse
import ctypes
import json
import os
from pathlib import Path
import shutil
import subprocess as sp
import sys
import uuid
import winreg

from support import ROOT, DEDICATED, diagnostic_directory, require_dedicated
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
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--wizard', action='store_true', help='Drive the installer UI on a private desktop')
    parser.add_argument('--mode', choices=('none','pin','desktop','both'), default='pin')
    parser.add_argument('--finish', choices=('open','close','x'), default='open')
    parser.add_argument('--pin-result', choices=('pinned','unconfirmed'), default='unconfirmed')
    parser.add_argument('--retarget', action='store_true', help='Retarget the fixture desktop link before removal')
    args = parser.parse_args()
    if args.retarget and (not args.wizard or args.mode not in ('desktop','both')):
        parser.error('--retarget requires --wizard --mode desktop or both')
    driver = Path(__file__).with_name('shortcuts-wizard.py')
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
        # Fixture-only overrides; never change the user's display language or touch SCM.
        lang=os.environ.get('TN_WIZARD_TEST_LANG','')
        assert lang in ('','1033','2052')
        if lang:nsi=nsi.replace('Function .onInit\n','Function .onInit\n  StrCpy $LANGUAGE '+lang+'\n')
        service=os.environ.get('TN_WIZARD_TEST_SERVICE','Official')
        assert service in ('Official','Owned')

        for old,new,expected in [
                ('RequestExecutionLevel admin','RequestExecutionLevel user',1),
                ('SetCompressor /SOLID lzma','SetCompressor zlib',1),
                ('"$PROGRAMFILES64\\TailNova"',f'"{install}"',3),
                ('$SMPROGRAMS',str(t/'programs'),3),
                ('Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\TailNova',key,1),
                ('$DESKTOP',str(t/'desktop'),4),
                (' HKLM ',' HKCU ',14)]:
            # Abort before compiling if release destinations have changed.
            count=nsi.count(old)
            assert count==expected,(old,count,expected)
            nsi=nsi.replace(old,new)
        assert ' HKLM ' not in nsi and '$SMPROGRAMS' not in nsi and '$PROGRAMFILES' not in nsi and '$DESKTOP' not in nsi
        # Record desktop requests only. No fixture may pin an app, open a user's
        # Explorer or launch a receiver. Both shell outcomes enter the real Finish page.
        result=args.pin_result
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
        'Probe' {[Console]::Out.Write('@PROBE@')}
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
        (t/'core-service.ps1').write_text(isolated.replace('@ROOT@',str(install).replace("'","''")).replace('@SERVICE@',service).replace('@PROBE@','OfficialRunning' if service=='Official' else 'OfficialStopped'),'utf-8')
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
            mode=args.mode
            finish=args.finish
            if args.wizard:
                # An optional UI driver exercises Welcome -> Install -> Finish.
                capture = ROOT/'build/diagnostics/screenshots/windows'/f'wizard-{lang or "system"}-{service}-{mode}'/'welcome.png'
                capture.parent.mkdir(parents=True,exist_ok=True)
                sp.run([sys.executable,driver,DEDICATED,setup,capture,mode,finish,result],check=True,timeout=130)
            else: silent_install()
            assert digest(install/'TailNova.exe')==digest(gui)
            for p in seed.iterdir():
                if p.is_file(): assert digest((install/'core'/p.name))==digest(p)
            with winreg.OpenKey(winreg.HKEY_CURRENT_USER,key) as k:
                assert winreg.QueryValueEx(k,'InstallLocation')[0]==str(install)
            pin_test=args.wizard and mode in ('pin','both')
            chose_desktop=args.wizard and mode in ('desktop','both')
            open_test=args.wizard and finish=='open'
            expected=''.join(s+'|' for s,on in [('pin',pin_test),('open',open_test)] if on)
            assert action_marker.exists()==bool(expected), (expected,action_marker.exists())
            if expected:
                assert action_marker.read_text()==expected
                action_marker.unlink()
            menu_link=t/'programs/TailNova.lnk'
            assert menu_link.is_file()==pin_test
            assert (t/'desktop/TailNova.lnk').is_file()==chose_desktop
            cli=install/'bin/tailnova.exe'
            for flags,expected in [(['update','--help'],b'--check'),(['up','--help'],b'tailnova up'),(['status','--help'],b'--json'),(['version'],str(json.loads((seed/'seed.json').read_text())['lock']['version']).encode())]:
                q=sp.run([cli,*flags],capture_output=True,timeout=10)
                assert q.returncode==0 and expected in q.stdout+q.stderr,(flags,q.returncode)
            # Test the public read-only CLI against the official service, without
            # compromising the private CLI used for core updates and health checks.
            if original and original['State']=='Running':
                official=Path(original['PathName'].strip('"')).with_name('tailscale.exe')
                actual=json.loads(sp.check_output([cli,'status','--json'],timeout=15))
                ref=json.loads(sp.check_output([official,'status','--json'],timeout=15))
                assert (actual['BackendState'],actual['Self']['ID'])==(ref['BackendState'],ref['Self']['ID'])
                assert sp.run([install/'TailNova.exe','--query-backend']).returncode==11
                if not dedicated or dedicated=='Stopped':
                    assert sp.run([install/'core/tailscale.exe','version','--daemon'],capture_output=True,timeout=18).returncode!=0
                print('PASS: same official backend and node via the public CLI; private health checks remain isolated')
            expected_entries=['TailNova.lnk'] if pin_test else []
            assert sorted(x.name for x in (t/'programs').iterdir())==expected_entries
            retarget=chose_desktop and args.retarget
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
            with_running_clients(silent_install)
            print('PASS: upgrade gracefully closed settings, its modal and the receiver; same-named unrelated app stayed open')
            assert digest(install/'TailNova.exe')==digest(gui)
            if retarget:assert desktop_link.read_bytes()==original_link, "repaired over user-edited shortcut"
            assert not action_marker.exists(), "silent repair must not open a GUI or change pins"
            assert (t/'desktop/TailNova.lnk').is_file()==chose_desktop
            assert menu_link.is_file()==pin_test, 'silent repair changed the Start menu choice'
            if mode=='both' and args.wizard and not retarget:
                # Only explicit choices are remembered; uncheck both on repair.
                repair_capture=capture.parent/'repair'/'welcome.png'
                repair_capture.parent.mkdir(exist_ok=True)
                sp.run([sys.executable,driver,DEDICATED,setup,repair_capture,'none','close',result,'both'],check=True,timeout=130)
                assert not menu_link.exists() and not desktop_link.exists() and not action_marker.exists()
            if args.wizard and mode=='none':
                # Simulate the previous installer's unconditional link. It must
                # not be promoted to consent on upgrade.
                with winreg.OpenKey(winreg.HKEY_CURRENT_USER,key,0,winreg.KEY_SET_VALUE) as k:
                    winreg.DeleteValue(k,'StartShortcut')
                sp.run(['powershell.exe','-NoProfile','-NonInteractive','-ExecutionPolicy','Bypass','-File',
                        t/'start-shortcuts.ps1','Add',t/'programs',install],check=True,timeout=30)
                assert menu_link.exists()
                silent_install()
                assert not menu_link.exists() and not action_marker.exists()
            assert state()==original,'official service changed during install or upgrade'
            sp.run([sys.executable,str(Path(__file__).with_name('installer-icons.py')),setup,install/'Uninstall.exe'],check=True,timeout=25)
            with_running_clients(lambda: sp.run([install/'Uninstall.exe','/S','_?='+str(install)],check=True,timeout=90),headless=True)
            print('PASS: uninstall reaped the verified headless remnant and closed receiver; same-named unrelated app stayed open')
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
