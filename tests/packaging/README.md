# Packaging tests

- `python tests/packaging/test.py offline`: no compiler, SDK, built artifacts, live services or network. Runs isolated Python fixture tests for native seed integrity and architecture, package CLI and checksum publication, cache preview/removal and safety, archive verification, Debian directory modes and tutorial policy.
- `python tests/packaging/test.py artifacts`: verifies the current release in `dist/` (seven canonical product files, compressed archive CRCs, aggregate/platform SHA256 manifests and optional APK manifest). Read-only; no rebuild or installation. `--dist <directory>` and `--version <version>` select another release explicitly.
- `python tests/desktop/windows/package-arch.py <amd64|arm64> <installer.exe>`: deep NSIS payload check against already-built current native GUI, core seed and updater; optional `--release <directory>` compares a separately prepared core release asset. Does not build, fetch, install or query SCM.
- On Linux, `python3 tests/packaging/desktop-core-smoke.py <package.deb>`: read-only package metadata, public directory layout, dependency and ELF architecture check. Requires `dpkg-deb`; does not execute payload by default. Add `--vm-daemon` **only inside a disposable, offline, native-architecture Linux VM** to start the bundled daemon with a generated private state directory/socket; no login, real VPN interface or system service installation.

All fixture writes and removals are confined to generated temporary directories. Artifact verification never publishes products or touches real build caches.
