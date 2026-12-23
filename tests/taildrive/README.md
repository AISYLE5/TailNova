# Taildrive verification

No test here needs a real tailnet or should change a user's shares.

- Run `python tests/taildrive/tutorial.py` to insert the localized tutorial snippets into an offline copy of the default policy. It also checks the existing-nodeAttrs case, default network and SSH rules, and read-only scope.
- Run the Android bridge host tests with `go -C tools/android/core test ./bridge`. The WebDAV client tests cover escaped paths, single-directory reads, HTTP failures, sorting and read-only methods.
- To exercise actual WebDAV XML and streaming, prepare the project's pinned Tailscale checkout with `tools/android/core/port-android.sh`. Copy `webdav_test.go.fixture` to its `feature/tailnova/drive_real_dav_test.go`, then run `go test -run TestRealWebDAVClient ./feature/tailnova` from that checkout. The server uses only loopback and generated sample files.
- The Windows native tests load the dialog resource from the built TailNova executable in fixture mode, without querying a real service or mapping a drive. They also verify resize behavior and recognition of the Taildrive root.
- On Linux, `tests/linux-native/test.sh` includes the GTK layout suite and `taildrive.py` mock workflow checks. `taildrive-mount.py` is a separate opt-in integration test: create **new network and private mount namespaces** in a disposable Linux VM; bring up loopback and assign the test endpoint `100.100.100.100/32` only there. As the ordinary desktop user, pass the rclone executable and the original network and mount namespace inode numbers to the script. It refuses to run as root or in the original namespaces. It creates synthetic files, serves them locally, mounts, reads, writes, and unmounts.

For release acceptance, use two disposable test nodes and a dedicated policy to check access-only, read-only and read/write grants, as well as account changes, private/official backend changes, offline shares and restart behavior. Do not use production folders for acceptance.
