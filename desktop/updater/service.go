// SPDX-License-Identifier: BSD-3-Clause
package main

import "errors"

type unitState struct{ present, running, startable bool }

const (
	modeAutomatic uint32 = 2
	modeManual    uint32 = 3
	modeDisabled  uint32 = 4
)

var missingCore = errors.New("TailNova core service is not installed or could not be verified")
