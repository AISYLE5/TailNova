# Windows desktop tests

Run from the repository root with PowerShell 7:

```powershell
pwsh -NoProfile -File tests/desktop/windows/test.ps1
pwsh -NoProfile -File tests/desktop/windows/test.ps1 -SkipBuild
pwsh -NoProfile -File tests/desktop/windows/test.ps1 -FixturesOnly
```

The default suite builds native tests for the host architecture, exercises isolated
installer logic in Windows PowerShell (as used by setup), Go supervisor and updater,
native UI/menu/transfer tests, and the Go/native bridge including the shared Unicode
ZIP fixture. `-SkipBuild` uses existing test binaries; `-FixturesOnly` exercises the
six isolated PowerShell fixtures and the Go supervisor without building the native
application. Go uses `GO`, PATH, or the repository's cached Go toolchain; the
supervisor test requires the pinned Tailscale module in the Go cache. Windows AMD64
runs the supervisor and bridge with Go's race detector.

The safe suite uses disposable filesystem trees, GUID-scoped registry fixtures and
named events, mocked service operations and a private desktop. It never intentionally
installs or uninstalls TailNova, changes the real PATH/Start layout, operates the live
SCM/network backend, or signs in to an account. Caller opt-in environment variables
are temporarily cleared, and the caller environment is restored even on failure.
Native ZIP and Go fixture failures leave their paths under `build/work/tests`.

## Read-only artifact checks

These require existing artifacts, not installation:

```powershell
python tests/desktop/windows/package-arch.py amd64 <installer.exe>
python tests/desktop/windows/installer-icons.py <installer.exe> <uninstaller.exe>
```

Package architecture also supports `arm64` and `--release <release-dir>`.
Icon verification renders only the given files without executing them.
Optional icon-cache notification requires both `--notify` and
`--dedicated-test-machine`; it affects only the files being checked.

## Dedicated Windows test machine only

Do not use these as part of the normal developer-host suite. Use a Windows test
machine with the expected installer toolchain, existing build and core artifacts, and
the supported official or private networking service. The E2E fixture rewrites
installer destinations and mocks service mutation, but it exercises actual NSIS,
creates temporary user registry entries and shortcuts, and reads live backend
status. Keep it away from a real user's desktop/account. The explicit
`--dedicated-test-machine` flag is required before any action.

```powershell
python tests/desktop/windows/installer-e2e.py --dedicated-test-machine
python tests/desktop/windows/installer-e2e.py --dedicated-test-machine --wizard --mode both --finish open --pin-result unconfirmed
python tests/desktop/windows/installer-e2e.py --dedicated-test-machine --wizard --mode desktop --finish close --retarget
python tests/desktop/windows/shell-actions.py --dedicated-test-machine <TailNova.exe>
```

The wizard options are `--mode none|pin|desktop|both`, `--finish open|close|x`,
`--pin-result pinned|unconfirmed`; `--retarget` requires the wizard with a desktop
link. Set `TN_WIZARD_TEST_LANG=1033|2052` and `TN_WIZARD_TEST_SERVICE=Official|Owned`
for the language/backend variants. The wizard requires pywin32 and Pillow.
`shortcuts-wizard.py` is the E2E runner's internal UI driver; it accepts only a
generated `windows-setup-*/fixture.exe` in `build/work/tests`, and must not be used
against a release installer. Screenshots go to `build/diagnostics/screenshots/windows`.

The Shell-action test requires a regular interactive user token, pywin32, and a private
desktop. It runs production post-setup entry points, so it is excluded from the safe
suite. The Start pin fixture has three modes:

```powershell
build/windows-tests-amd64/start-pin-menu-test.exe --signals
build/windows-tests-amd64/start-pin-menu-test.exe --dedicated-test-machine --unindexed <empty-temp-dir>
build/windows-tests-amd64/start-pin-menu-test.exe --dedicated-test-machine <shortcut.lnk> <target.exe>
```

The default `--signals` mode tests only two uniquely named return events. The
dedicated modes inspect actual Shell/Start behavior, with the unindexed mode creating
and then removing its temporary link. No automatic real Start pinning is tested.

The updater's real installed-service/archive integration is disabled by default.
Only on a dedicated machine, follow the applicable Go tests' explicit environment
opt-ins and invoke them directly (not through `test.ps1`).

Native test builds live in `build/windows-tests-amd64` or `build/windows-tests-arm64`, separate from the release GUI and its CMake cache.
