// SPDX-License-Identifier: BSD-3-Clause
package main

import (
	"bufio"
	"crypto/ecdh"
	"crypto/rand"
	"encoding/hex"
	"fmt"
	"os"
	"path/filepath"
	"strings"
	"time"

	"github.com/flynn/noise"
)

func identity(dir string, create bool) (noise.DHKey, error) {
	path := filepath.Join(dir, "identity")
	if create {
		if err := os.MkdirAll(dir, 0700); err != nil {
			return noise.DHKey{}, err
		}
		k, err := suite.GenerateKeypair(rand.Reader)
		if err != nil {
			return k, err
		}
		f, err := os.OpenFile(path, os.O_CREATE|os.O_EXCL|os.O_WRONLY, 0600)
		if err != nil {
			return k, err
		}
		_, err = f.Write(k.Private)
		closeErr := f.Close()
		if err != nil {
			return k, err
		}
		return k, closeErr
	}
	p, err := os.ReadFile(path)
	if err != nil {
		return noise.DHKey{}, err
	}
	k, err := ecdh.X25519().NewPrivateKey(p)
	if err != nil {
		return noise.DHKey{}, err
	}
	return noise.DHKey{Private: p, Public: k.PublicKey().Bytes()}, nil
}
func main() {
	if len(os.Args) != 3 {
		os.Exit(2)
	}
	dir := os.Args[2]
	key, err := identity(dir, os.Args[1] == "init")
	if err != nil {
		os.Exit(2)
	}
	if os.Args[1] == "init" || os.Args[1] == "public" {
		fmt.Printf("%x\n", key.Public)
		return
	}
	if os.Args[1] != "serve" {
		os.Exit(2)
	}
	var e *engine
	input := bufio.NewScanner(os.Stdin)
	input.Buffer(nil, 352000)
	for input.Scan() {
		fields := strings.SplitN(input.Text(), " ", 3)
		profile, err := os.ReadFile(filepath.Join(dir, "peer"))
		cfg := strings.Fields(string(profile))
		if err != nil || len(cfg) != 3 || !nodePattern.MatchString(cfg[0]) || !nodePattern.MatchString(cfg[1]) {
			e = nil
			fmt.Println("ERR")
			continue
		}
		remote, err := hex.DecodeString(cfg[2])
		if err != nil || len(remote) != 32 {
			e = nil
			fmt.Println("ERR")
			continue
		}
		if e == nil || e.local != cfg[0] || e.peer != cfg[1] || string(e.remote) != string(remote) {
			e = &engine{local: cfg[0], peer: cfg[1], key: key, remote: remote}
		}
		fmt.Println(e.dispatch(fields, time.Now()))
	}
}

// Reject a different selection without discarding the configured session.
func (e *engine) dispatch(fields []string, now time.Time) string {
	if len(fields) != 3 || fields[0] != e.local || fields[1] != e.peer {
		return "ERR"
	}
	return e.command(fields[2], now)
}
