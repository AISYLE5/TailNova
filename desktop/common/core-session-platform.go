// SPDX-License-Identifier: BSD-3-Clause
package ipnlocal

import "tailscale.com/ipn/ipnstate"

func (b *LocalBackend) tailnovaAppendPlatformStateLocked(st *ipnstate.Status) {
	if !b.tailnovaBypassCurrentLocked() {
		return
	}
	st.TailNovaBypassStates = b.tailnovaBypassStatesLocked()
	st.TailNovaBypassSnapshot = b.tailnovaSnapshot
}
