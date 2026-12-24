// SPDX-License-Identifier: BSD-3-Clause
package main

import (
	"errors"
	"fmt"
	"os"
	"path/filepath"
)

// Both service managers save an official startup preference before blocking
// the official service. Never infer ownership from a disabled/masked service.
func (s platformService) officialModeFile() string {
	return filepath.Join(s.root, ".official-start-mode")
}
func (s platformService) originalOfficialMode() (uint32, error) {
	p := s.officialModeFile()
	st, e := os.Lstat(p)
	if os.IsNotExist(e) {
		return 0, nil
	}
	if e != nil {
		return 0, e
	}
	if !st.Mode().IsRegular() || st.Size() != 1 {
		return 0, errors.New("invalid official startup backup")
	}
	b, e := os.ReadFile(p)
	if e != nil {
		return 0, e
	}
	if string(b) == "2" {
		return modeAutomatic, nil
	}
	if string(b) == "3" {
		return modeManual, nil
	}
	return 0, errors.New("invalid official startup backup")
}
func (s platformService) rememberOfficialMode(mode uint32) error {
	if mode != modeAutomatic && mode != modeManual {
		return errors.New("invalid original official mode")
	}
	old, e := s.originalOfficialMode()
	if e != nil {
		return e
	}
	if old != 0 {
		if old != mode {
			return errors.New("official startup policy changed externally; switch to official first")
		}
		return nil
	}
	f, e := os.OpenFile(s.officialModeFile(), os.O_CREATE|os.O_EXCL|os.O_WRONLY, 0600)
	if e != nil {
		return e
	}
	_, e = fmt.Fprint(f, mode)
	if e == nil {
		e = f.Sync()
	}
	e = errors.Join(e, f.Close())
	if e != nil {
		os.Remove(s.officialModeFile())
	}
	return e
}
func (s platformService) enableMode(k string) (uint32, error) {
	if k == "official" {
		m, e := s.originalOfficialMode()
		if e != nil {
			return 0, e
		}
		if m != 0 {
			return m, nil
		}
	}
	return modeAutomatic, nil
}
func (s platformService) finishPolicy(k string) error {
	if k != "official" {
		return nil
	}
	e := os.Remove(s.officialModeFile())
	if os.IsNotExist(e) {
		return nil
	}
	return e
}
