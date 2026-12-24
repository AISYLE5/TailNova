// SPDX-License-Identifier: BSD-3-Clause
package main

import (
	"context"
	"errors"
	"io"
	"maps"
	"net/http"
	"os"
	"path/filepath"
	"strings"
	"time"
	"unsafe"

	"golang.org/x/sys/windows"
	"tailscale.com/client/local"
	"tailscale.com/drive"
	"tailscale.com/drive/driveimpl"
	"tailscale.com/ipn"
	"tailscale.com/paths"
	"tailscale.com/tailcfg/nodecap"
	"tailscale.com/types/views"
)

func init() { subCommands["tailnova-drive-server"] = &tailnovaDriveCommand }

var tailnovaDriveCommand = tailnovaRunDrive

// Never accept a caller-selected socket, arbitrary binding, or elevated token.
func tailnovaDriveSocket() (string, error) {
	socket := paths.DefaultTailscaledSocket()
	if !strings.EqualFold(socket, paths.WindowsProtectedPipePrefix+"TailNova\\tailscaled") {
		return "", errors.New("private drive core socket unavailable")
	}
	return socket, nil
}

func tailnovaDriveAllowed() bool {
	token := windows.GetCurrentProcessToken()
	user, err := token.GetTokenUser()
	if err != nil || user.User.Sid == nil || user.User.Sid.IsWellKnown(windows.WinLocalSystemSid) {
		return false
	}
	var elevation, size uint32
	if windows.GetTokenInformation(token, windows.TokenElevation, (*byte)(unsafe.Pointer(&elevation)), 4, &size) != nil ||
		size != 4 || elevation != 0 {
		return false
	}
	var needed uint32
	if windows.GetTokenInformation(token, windows.TokenIntegrityLevel, nil, 0, &needed) != windows.ERROR_INSUFFICIENT_BUFFER ||
		needed < uint32(unsafe.Sizeof(windows.Tokenmandatorylabel{})) || needed > 4096 {
		return false
	}
	buf := make([]byte, needed)
	if windows.GetTokenInformation(token, windows.TokenIntegrityLevel, &buf[0], needed, &size) != nil {
		return false
	}
	sid := (*windows.Tokenmandatorylabel)(unsafe.Pointer(&buf[0])).Label.Sid
	if sid == nil || sid.SubAuthorityCount() == 0 || sid.SubAuthority(uint32(sid.SubAuthorityCount()-1)) >= 0x3000 {
		return false
	}
	return tailnovaDriveActiveSession()
}

// WTSActive includes the locked desktop. Disconnect/fast user switching does
// not qualify. Query our own session, not the console session (RDP is supported).
func tailnovaDriveActiveSession() bool {
	var session uint32
	if windows.ProcessIdToSessionId(uint32(os.Getpid()), &session) != nil || session == 0 {
		return false
	}
	query := windows.NewLazySystemDLL("wtsapi32.dll").NewProc("WTSQuerySessionInformationW")
	if query.Find() != nil {
		return false
	}
	var data uintptr
	var size uint32
	const wtsConnectState = 8
	ok, _, _ := query.Call(0, uintptr(session), wtsConnectState,
		uintptr(unsafe.Pointer(&data)), uintptr(unsafe.Pointer(&size)))
	if ok == 0 || data == 0 {
		return false
	}
	defer windows.WTSFreeMemory(data)
	return size >= 4 && *(*uint32)(unsafe.Pointer(data)) == windows.WTSActive
}

func tailnovaRunDrive(args []string) error {
	if len(args) != 0 || !tailnovaDriveAllowed() {
		return errors.New("drive server requires an active non-elevated desktop session")
	}
	socket, err := tailnovaDriveSocket()
	if err != nil {
		return err
	}
	// The core has one global server address; a second session must never
	// overwrite it. Hold a unique named object for the lifetime of this process.
	name, _ := windows.UTF16PtrFromString("Global\\TailNova.PrivateDriveServer")
	guard, err := windows.CreateMutex(nil, false, name)
	if guard != 0 {
		defer windows.CloseHandle(guard)
	}
	if err != nil || guard == 0 {
		return errors.New("another drive server owns this core")
	}

	ctx, cancel := context.WithCancel(context.Background())
	defer cancel()
	go func() { _, _ = io.Copy(io.Discard, os.Stdin); cancel() }()
	client := &local.Client{Socket: socket, UseSocketOnly: true}
	mask := ipn.NotifyInitialDriveShares | ipn.NotifyInitialState | ipn.NotifyNoNetMap
	watcher, err := client.WatchIPNBus(ctx, mask)
	if err != nil {
		return errors.New("private drive watch unavailable")
	}
	defer watcher.Close()
	// Status reads use the same user token, protected pipe and actor as the
	// open watch; no reconnect of the watch and no fallback to the official core.
	verify := func(ctx context.Context, expected map[string]string) (string, bool) {
		if !tailnovaDriveActiveSession() {
			return "", false
		}
		ctx, cancel := context.WithTimeout(ctx, 5*time.Second)
		defer cancel()
		identity := func() (string, bool) {
			status, err := client.StatusWithoutPeers(ctx)
			if err != nil || status.BackendState != "Running" || status.Self == nil ||
				status.Self.ID == "" || status.Self.UserID == 0 || !status.Self.HasCap(nodecap.TaildriveShare) {
				return "", false
			}
			return string(status.Self.ID) + "/" + status.Self.UserID.String(), true
		}
		owner, ok := identity()
		if !ok || expected == nil {
			return owner, ok
		}
		list, err := client.DriveShareList(ctx)
		if err != nil {
			return "", false
		}
		confirmed, valid := tailnovaDriveShares(ipn.Notify{DriveShares: views.SliceOfViews(list)})
		if !valid || !maps.Equal(confirmed, expected) {
			return "", false
		}
		after, ok := identity()
		return owner, ok && after == owner

	}
	register := func(ctx context.Context, addr, session, identity string) error {
		ctx, cancel := context.WithTimeout(ctx, 5*time.Second)
		defer cancel()
		return tailnovaRegisterDrive(ctx, client.DoLocalRequest, addr, session, identity)
	}
	return tailnovaDriveWatch(ctx, watcher.Next, verify, register, cancel)
}

// Use the upstream endpoint and body. The pinned private core requires both
// identity headers and rejects a prior profile or lost session; never retry without them.
func tailnovaRegisterDrive(ctx context.Context, do func(*http.Request) (*http.Response, error), addr, session, identity string) error {
	if session == "" || identity == "" {
		return errors.New("private drive identity unavailable")
	}
	req, err := http.NewRequestWithContext(ctx, http.MethodPut, "http://local-tailscaled.sock/localapi/v0/drive/fileserver-address", strings.NewReader(addr))
	if err != nil {
		return err
	}
	req.Header.Set("X-TailNova-Drive-Session", session)
	req.Header.Set("X-TailNova-Drive-Identity", identity)
	resp, err := do(req)
	if err != nil {
		return err
	}
	defer resp.Body.Close()
	if resp.StatusCode != http.StatusCreated {
		return errors.New("private drive registration denied")
	}
	return nil
}

func tailnovaDriveShares(n ipn.Notify) (map[string]string, bool) {
	if n.DriveShares.IsNil() {
		return nil, false
	}
	shares := make(map[string]string, n.DriveShares.Len())
	for _, share := range n.DriveShares.All() {
		if !share.Valid() {
			return nil, false
		}
		name, err := drive.NormalizeShareName(share.Name())
		path := share.Path()
		// Never serve a different OS user, UNC path, relative path or device.
		volume := filepath.VolumeName(path)
		if err != nil || name != share.Name() || share.As() != "" ||
			!filepath.IsAbs(path) || len(volume) != 2 || volume[1] != ':' ||
			strings.ContainsRune(path, 0) {
			return nil, false
		}
		if _, exists := shares[name]; exists {
			return nil, false
		}
		shares[name] = filepath.Clean(path)
	}
	return shares, true
}

// The stream's initial notification must contain Running and the complete share
// list. Only change handlers when the map changes; keep the listener and token
// stable. A terminated stream is never retried by this child.
func tailnovaDriveWatch(ctx context.Context, next func() (ipn.Notify, error),
	verify func(context.Context, map[string]string) (string, bool), register func(context.Context, string, string, string) error, stop func()) error {
	var server *driveimpl.FileServer
	defer func() {
		if server != nil {
			server.Close()
		}
	}()
	var current map[string]string
	var identity string
	var session string
	for {
		n, err := next()
		if err != nil || ctx.Err() != nil {
			return nil
		}
		if n.State != nil && *n.State != ipn.Running {
			return nil
		}
		if n.ErrMessage != nil && *n.ErrMessage != "" {
			return nil
		}
		if server != nil && n.SessionID != "" && n.SessionID != session {
			return nil
		}
		if server == nil {
			if n.State == nil || n.SessionID == "" || n.DriveShares.IsNil() {
				return nil
			}
			session = n.SessionID
		} else if n.State == nil && n.SelfChange == nil && n.Prefs == nil && n.DriveShares.IsNil() {
			continue
		}
		var shares map[string]string
		if !n.DriveShares.IsNil() {
			var valid bool
			shares, valid = tailnovaDriveShares(n)
			if !valid || len(shares) == 0 {
				return nil
			}
		}
		account, ok := verify(ctx, shares)
		if !ok || (identity != "" && identity != account) {
			return nil
		}
		identity = account
		if shares == nil {
			continue
		}

		if maps.Equal(current, shares) {
			continue
		}
		if server == nil {
			server, err = driveimpl.NewFileServer()
			if err != nil {
				return errors.New("could not start private drive file server")
			}
			server.SetShares(shares)
			// Confirm the account again before announcing the endpoint. Never
			// print the capability-bearing address or raw API errors.
			account, ok = verify(ctx, shares)
			if !ok || account != identity {
				return nil
			}
			if register(ctx, server.Addr(), session, identity) != nil {
				return errors.New("private drive registration failed")
			}
			go func() { _ = server.Serve(); stop() }()
		} else {
			server.SetShares(shares)
		}
		current = shares
	}
}
