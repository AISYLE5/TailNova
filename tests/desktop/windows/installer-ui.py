#!/usr/bin/env python3
"""Safe installer-page UI regression on a normal Windows developer machine.

Builds tiny fixture EXEs from the real package.nsi page functions. All real
installation, service, registry and shell actions are deleted or substituted
with marker writes before compilation. Interactive fixtures run on a private,
never-activated Win32 desktop. No production installer is executed. Captures:
build/diagnostics/screenshots/windows/installer-ui-*/
"""
import argparse
from pathlib import Path
import os
import re
import shutil
import subprocess
import sys
import time

from PIL import Image, ImageChops
from support import ROOT, diagnostic_directory

SRC = ROOT / "desktop/windows"
DRIVER = Path(__file__).with_name("shortcuts-wizard.py")
MODES = {"none": (0, 0), "pin": (1, 0), "desktop": (0, 1), "both": (1, 1)}


def replace(source, old, new):
    assert source.count(old) == 1, old
    return source.replace(old, new)


def cut(source, first, last, replacement=""):
    assert source.count(first) == source.count(last) == 1, (first, last)
    start, end = source.index(first), source.index(last)
    assert start < end
    return source[:start] + replacement + source[end:]


def fixture_source(language, status, initial):
    source = (SRC / "package.nsi").read_text("utf8")
    source = replace(source, "RequestExecutionLevel admin", "RequestExecutionLevel user")
    source = replace(source, "!define MUI_CUSTOMFUNCTION_UNGUIINIT un.InitPlainHeader\n", "")
    source = replace(source, "!insertmacro MUI_UNPAGE_CONFIRM\n", "")
    source = replace(source, '!define MUI_PAGE_CUSTOMFUNCTION_LEAVE un.ProgressPageLeave\n'
                     '!define MUI_INSTFILESPAGE_ABORTHEADER_TEXT "$(UninstallFailureTitle)"\n'
                     '!define MUI_INSTFILESPAGE_ABORTHEADER_SUBTEXT "$(FailureSubtitle)"\n'
                     '!insertmacro MUI_UNPAGE_INSTFILES\n', "")
    source = replace(source, '!define MUI_UNICON "tailnova.ico"\n', "")
    source = cut(source, "!macro CORE action\n", "Function .onInit\n")
    pin, desktop = MODES[initial]
    # Only the environment-independent visual/init fields survive here. The
    # fixed path is DISPLAY ONLY and no registry or SCM operation is present.
    architecture_failure = """  StrCpy $Failure 1
  SetErrorLevel 1
  IfSilent 0 +2
  Abort
""" if status == "WrongArch" else ""
    transaction_failure = """  StrCpy $Failure "$(ErrBusy)"
  !insertmacro TNFailurePanel
""" if status == "TransactionError" else ""
    source = cut(source, "Function .onInit\n", "; Keep native wizard buttons", f'''Function .onInit
  StrCpy $LANGUAGE {language}
  SetAutoClose true
  StrCpy $Failure ""
{architecture_failure}  StrCpy $INSTDIR "$PROGRAMFILES64\\TailNova"
  StrCpy $FinishShown 0
  StrCpy $OpenChoice 0
  StrCpy $StartOwned {pin}
  StrCpy $PinChoice {pin}
  StrCpy $DesktopChoice {desktop}
FunctionEnd

''')
    source = cut(source, "Function un.InitPlainHeader\n", "!macro PlainPage\n")
    source = cut(source, "!macro TNSHORTCUT action folder\n",
                 "; The primary button explicitly requests Open")
    source = replace(source, """    Exec '"$INSTDIR\\TailNova.exe" --setup-open'""",
                     '''    FileOpen $0 "$EXEDIR\\opened.txt" w
    FileWrite $0 "open"
    FileClose $0''')
    # Keep real page functions / finish behavior; replace entire transaction,
    # including both production sections, with an inert simulated result.
    assert source.count('Section "TailNova"') == 1
    source = source[:source.index('Section "TailNova"')] + f'''Section "TailNova"
  !insertmacro Progress "$(ProgressFiles)"
  IfSilent +2
  Sleep 1500
  !insertmacro Progress "$(ProgressSettings)"
  IfSilent +2
  Sleep 1500
{transaction_failure}  !insertmacro Progress "$(ProgressFinish)"
  IfSilent +2
  Sleep 1200
  FileOpen $0 "$EXEDIR\\result.txt" w
  FileWrite $0 "{status}|$PinChoice|$DesktopChoice"
  FileClose $0
SectionEnd
'''
    # Fail closed if production side effects ever move out of those sections.
    denied = re.compile(r"^\s*(?:Exec(?:Wait|Shell)?|nsExec::\w+|File(?!Open|Write|Close)|"
                        r"WriteReg\w+|ReadReg\w+|DeleteReg\w+|SetRegView|"
                        r"SetShellVarContext|WriteUninstaller|CreateShortCut|"
                        r"Delete|RMDir|CreateDirectory|SetOutPath)\b", re.I | re.M)
    assert not denied.search(source), denied.search(source)
    assert "$INSTDIR\\TailNova.exe" not in source
    assert "CORE " not in source and "TNSHORTCUT" not in source and "SEED" not in source
    assert set(re.findall(r'FileOpen \$0 "([^"]+)"', source)) == {
        r"$EXEDIR\result.txt", r"$EXEDIR\opened.txt"}
    assert source.count("Page custom ") == 2
    return source


def run(language, status, mode, finish, initial, captures, silent=False):
    with diagnostic_directory("windows-ui-") as work:
        (work / "ui-only-fixture").write_text("UI only; no system operations", "utf8")
        shutil.copy2(SRC / "tailnova.ico", work / "tailnova.ico")
        shutil.copy2(SRC / "installer-strings.nsh", work / "installer-strings.nsh")
        nsi = work / "fixture.nsi"
        nsi.write_bytes(fixture_source(language, status, initial).encode("utf8"))
        exe = work / "fixture.exe"
        subprocess.run(["makensis", "/V2", "/DTARGET_ARCH=amd64",
                        f"/DOUTPUT={exe}", "/DVERSION=1.0.0", str(nsi)], check=True,
                       cwd=work)
        env = dict(os.environ, TN_WIZARD_TEST_LANG=str(language))
        error = status in ("WrongArch", "TransactionError")
        if silent:
            p = subprocess.run([str(exe), "/S"], cwd=work, timeout=15)
            assert (p.returncode != 0) == error, p.returncode
            selected = MODES[initial]
            assert not (work / "opened.txt").exists()
        else:
            captures.mkdir(parents=True, exist_ok=True)
            # The driver uses a private desktop, never switches the user's
            # visible desktop, and does not need any installed TailNova service.
            subprocess.run([sys.executable, str(DRIVER), "--ui-only-fixture",
                            str(exe), str(captures / "options.png"), mode,
                            finish, "unused", initial], env=env, check=True, timeout=35)
            selected = MODES.get(mode, MODES["none"])
            assert (work / "opened.txt").exists() == (finish == "open" and not error)
        if error:
            assert not (work / "result.txt").exists() and not (work / "opened.txt").exists()
        else:
            assert (work / "result.txt").read_text("utf8") == f"{status}|{selected[0]}|{selected[1]}"
        print("PASS", language, status, mode, finish, initial, "silent" if silent else "private desktop", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--quick", action="store_true", help="One Chinese and one English preview")
    args = parser.parse_args()
    root = ROOT / "build/diagnostics/screenshots/windows" / ("installer-ui-" + time.strftime("%Y%m%d-%H%M%S"))
    cases = [(2052, "Owned", "none", "close", "none"),
             (1033, "ConflictStopped", "both", "open", "none")]
    if not args.quick:
        cases += [(2052, "ConflictStopped", "pin", "open", "none"),
                  (2052, "OwnedStopped", "desktop", "x", "none"),
                  (1033, "Owned", "desktop", "x", "none"),
                  (1033, "OwnedStopped", "none", "close", "none"),
                  (1033, "Owned", "both", "close", "both")]
    # Existing choices are restored in the last interactive case.
    results = {}
    for language, status, mode, finish, initial in cases:
        dest = root / f"{language}-{status}-{mode}-{initial}"
        run(language, status, mode, finish, initial, dest)
        if initial == "none":
            for page in ("options.png", "finish.png"):
                key = language, page
                image = Image.open(dest / page).convert("RGB")
                contents = (dest / page.replace(".png", ".txt")).read_text("utf8")
                if key in results:
                    prior, prior_text = results[key]
                    # The same visible form, irrespective of mock service
                    # result. Permit tiny native focus/antialias paint changes
                    # but not text/control geometry or layout changes.
                    assert contents == prior_text and image.size == prior.size
                    diff = ImageChops.difference(image, prior).convert("L")
                    changed = sum(diff.histogram()[26:])
                    assert changed < image.width * image.height * .003, (language, status, page, changed)
                else:
                    results[key] = image, contents
    for lang in (2052, 1033):
        for status, mode in (("WrongArch", "fail-arch"), ("TransactionError", "fail-transaction")):
            run(lang, status, mode, "close", "none", root / f"{lang}-{status}")
            if not args.quick:
                run(lang, status, mode, "close", "none", root, silent=True)
    if not args.quick:
        for status in ("Owned", "ConflictStopped", "OwnedStopped"):
            run(1033, status, "none", "close", "both", root, silent=True)
    print("PASS: neutral service-independent setup/finish, native options, shortcuts, Open/Close/silent", root)


if __name__ == "__main__":
    main()
