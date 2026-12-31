// SPDX-License-Identifier: BSD-3-Clause
package osrouter

import (
	"net/netip"

	"tailscale.com/tnandroidroute"
	"tailscale.com/tsconst"
)

func (r *linuxRouter) tailnovaAndroidRules(enable bool) error {
	return route.ReconcileCore(enable, r.getV6Available(), uint32(tailscaleRouteTable.Num),
		tsconst.LinuxSubnetRouteMarkNum, tsconst.LinuxBypassMarkNum, tsconst.LinuxFwmarkMaskNum)
}

func (r *linuxRouter) tailnovaAndroidRouteChanged(prefixes []netip.Prefix) {
	// Only default routes and RPDB-wide changes affect the forwarding
	// table. TailNova bypass destinations are handled independently.
	if !defaultRouteChanged(prefixes) {
		return
	}
	r.mu.Lock()
	defer r.mu.Unlock()
	if r.closed.Load() {
		return
	}
	if err := r.tailnovaAndroidRules(true); err != nil {
		r.tailnovaAndroidRouteErr = err
		r.health.SetRouterHealth(err)
		r.logf("Android routing policy: %v", err)
	} else if r.tailnovaAndroidRouteErr != nil {
		if r.health.RouterHealth() == r.tailnovaAndroidRouteErr {
			r.health.SetRouterHealth(nil)
		}
		r.tailnovaAndroidRouteErr = nil
	}
}

func defaultRouteChanged(prefixes []netip.Prefix) bool {
	for _, p := range prefixes {
		if !p.IsValid() || p.Bits() == 0 {
			return true
		}
	}
	return false
}
