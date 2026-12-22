// SPDX-License-Identifier: BSD-3-Clause
// Compiled inside the checksum-pinned upstream CLI only for TailNova desktop builds.
package cli

import (
    "context"
    "encoding/json"
    "errors"
    "io"
    "net/url"
    "os"
    "os/exec"
    "path/filepath"
    "runtime"
    "strings"
    "time"
)

// Consume only the bundled CLI's structured stream, not terminal text, QR data,
// web content, or a URL supplied by another app. Never print an authorization URL.
func tnLoginStream(r io.Reader, open func(string) error) error {
    dec := json.NewDecoder(io.LimitReader(r, 2<<20))
    last := ""
    for {
        var m struct { AuthURL, Error string }
        if err := dec.Decode(&m); err == io.EOF { return nil } else if err != nil { return err }
        if m.Error != "" { return errors.New("network core rejected sign-in") }
        if m.AuthURL == "" || m.AuthURL == last { continue }
        u, err := url.Parse(m.AuthURL)
        if err != nil || len(m.AuthURL)>8192 || u.Scheme!="https" || u.Hostname()=="" || u.User!=nil || strings.ContainsAny(m.AuthURL, "\r\n\x00") { return errors.New("invalid authorization URL") }
        if err := open(m.AuthURL); err != nil { return err }
        last=m.AuthURL
    }
}

func tnAccount(ctx context.Context, action string) int {
    ctx, cancel := context.WithTimeout(ctx, 3*time.Minute)
    defer cancel()
    exe,err := os.Executable()
    if err!=nil || (action!="login" && action!="logout") { return 1 }
    args:=[]string{"logout"}
    if action=="login" {args=[]string{"up","--json","--timeout=150s"}}
    if runtime.GOOS=="linux" {
        // Only the exact, package-owned CLI is elevated, never the GUI/browser.
        exe="/usr/lib/tailnova/core/tailscale"
        if os.Geteuid()!=0 {
            args=append([]string{"--disable-internal-agent",exe},args...)
            exe="/usr/bin/pkexec"
        }
    }
    cmd:=exec.CommandContext(ctx,exe,args...)
    if action=="logout" { if err:=cmd.Run();err!=nil{return 1};return 0 }
    out,err:=cmd.StdoutPipe()
    if err!=nil || cmd.Start()!=nil{return 1}
    err=tnLoginStream(out,func(s string) error {
        if runtime.GOOS=="windows" {
            return exec.CommandContext(ctx,filepath.Join(os.Getenv("SystemRoot"),"System32","rundll32.exe"),"url.dll,FileProtocolHandler",s).Run()
        }
        return exec.CommandContext(ctx,"/usr/bin/gio","open",s).Run()
    })
    if err!=nil { cancel();_ = out.Close() }
    wait:=cmd.Wait()
    if err!=nil || wait!=nil {return 1}
    return 0
}
