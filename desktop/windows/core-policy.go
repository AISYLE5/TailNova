// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"encoding/json"
	"errors"
	"fmt"
	"net"
	"net/netip"
	"os"
	"path/filepath"
	"slices"
	"strings"

	"golang.org/x/sys/windows"
	"golang.zx2c4.com/wireguard/windows/tunnel/winipcfg"
	"tailscale.com/atomicfile"
	"tailscale.com/paths"
)

// A distinctive metric on a destination-specific route does not override an
// existing equally specific route. Such a route is never modified or claimed.
const ownedMetric = 0x544e

type winRoute struct {
	LUID        winipcfg.LUID
	Destination netip.Prefix
	Gateway     netip.Addr
}

func winRoutePath() string {
	return filepath.Join(paths.DefaultTailscaledStateDir(), "bypass-routes.json")
}
func loadWinRoutes() ([]winRoute, error) {
	raw, e := os.ReadFile(winRoutePath())
	if os.IsNotExist(e) {
		return nil, nil
	}
	if e != nil {
		return nil, e
	}
	var routes []winRoute
	e = json.Unmarshal(raw, &routes)
	if e != nil || len(routes) > MaxRules {
		return nil, fmt.Errorf("invalid bypass route journal")
	}
	for _, r := range routes {
		if !r.Destination.IsValid() || r.Destination.Bits() == 0 || !r.Gateway.IsValid() || r.LUID == 0 {
			return nil, fmt.Errorf("invalid bypass route journal")
		}
	}
	return routes, nil
}
func saveWinRoutes(routes []winRoute) error {
	if len(routes) == 0 {
		e := os.Remove(winRoutePath())
		if os.IsNotExist(e) {
			return nil
		}
		return e
	}
	raw, e := json.Marshal(routes)
	if e != nil {
		return e
	}
	return atomicfile.WriteFile(winRoutePath(), raw, 0600)
}
func (r winRoute) remove() error {
	installed, e := r.LUID.Route(r.Destination, r.Gateway)
	if errors.Is(e, windows.ERROR_NOT_FOUND) || errors.Is(e, windows.ERROR_FILE_NOT_FOUND) {
		return nil
	}
	if e != nil {
		return e
	}
	if installed.Metric != ownedMetric || installed.Protocol != winipcfg.RouteProtocolNetMgmt {
		return nil // ownership was retired by an external replacement; never delete it
	}
	return installed.Delete()
}

// Returns whether the durable journal must be retained if verification
// fails. A successful creation with an uncertain query is not safely erased.
func (r winRoute) create() (pending bool, err error) {
	row := &winipcfg.MibIPforwardRow2{}
	row.Init()
	row.InterfaceLUID = r.LUID
	if e := row.DestinationPrefix.SetPrefix(r.Destination); e != nil {
		return false, e
	}
	if e := row.NextHop.SetAddr(r.Gateway); e != nil {
		return false, e
	}
	row.Protocol = winipcfg.RouteProtocolNetMgmt
	row.Metric = ownedMetric
	if e := row.Create(); e != nil {
		return false, e
	}
	installed, e := r.LUID.Route(r.Destination, r.Gateway)
	if e != nil {
		if errors.Is(e, windows.ERROR_NOT_FOUND) || errors.Is(e, windows.ERROR_FILE_NOT_FOUND) {
			return false, fmt.Errorf("Windows route disappeared after create: %w", e)
		}
		return true, fmt.Errorf("Windows route ownership uncertain: %w", e)
	}
	if installed.Metric != ownedMetric || installed.Protocol != winipcfg.RouteProtocolNetMgmt {
		return false, fmt.Errorf("Windows bypass route was replaced during creation")
	}
	return true, nil
}

// One coherent interface and route-table snapshot per reconciliation, rather
// than querying the OS again for every explicit bypass destination.
func newWinRoutePlanner(tun winipcfg.LUID, old []winRoute) func(RuleSpec) (winRoute, bool, error) {
	ifaces, ifaceErr := net.Interfaces()
	byName := map[string]net.Interface{}
	for _, iface := range ifaces {
		if iface.Flags&net.FlagUp != 0 {
			byName[iface.Name] = iface
		}
	}
	luids := map[string]winipcfg.LUID{}
	tables := map[bool][]winipcfg.MibIPforwardRow2{}
	failures := map[bool]error{}
	return func(spec RuleSpec) (winRoute, bool, error) {
		if ifaceErr != nil {
			return winRoute{}, false, ifaceErr
		}
		dst, _ := netip.ParsePrefix(spec.Destination)
		luid := luids[spec.Interface]
		if luid == 0 {
			if iface, ok := byName[spec.Interface]; ok {
				var err error
				luid, err = winipcfg.LUIDFromIndex(uint32(iface.Index))
				if err != nil {
					return winRoute{}, false, err
				}
				luids[spec.Interface] = luid
			}
		}
		if luid == 0 || luid == tun {
			return winRoute{}, false, fmt.Errorf("unavailable bypass interface %q", spec.Interface)
		}
		v4 := dst.Addr().Is4()
		routes, loaded := tables[v4]
		if !loaded {
			family := winipcfg.AddressFamily(windows.AF_INET6)
			if v4 {
				family = winipcfg.AddressFamily(windows.AF_INET)
			}
			routes, failures[v4] = winipcfg.GetIPForwardTable2(family)
			tables[v4] = routes
		}
		if err := failures[v4]; err != nil {
			return winRoute{}, false, err
		}
		return selectWinRoute(spec, dst, luid, tun, old, routes)
	}
}
func selectWinRoute(spec RuleSpec, dst netip.Prefix, luid, tun winipcfg.LUID, old []winRoute, routes []winipcfg.MibIPforwardRow2) (winRoute, bool, error) {
	var best *winipcfg.MibIPforwardRow2
	for i := range routes {
		r := &routes[i]
		p := r.DestinationPrefix.Prefix()
		if r.Metric == ownedMetric && r.Protocol == winipcfg.RouteProtocolNetMgmt {
			if slices.Contains(old, winRoute{r.InterfaceLUID, p, r.NextHop.Addr()}) {
				continue
			}
		}
		if r.InterfaceLUID == tun || !p.Overlaps(dst) {
			continue
		}
		if r.InterfaceLUID != luid && p.Bits() >= dst.Bits() {
			return winRoute{}, false, fmt.Errorf("a competing interface has an equal or more-specific route for %v", dst)
		}
		if r.InterfaceLUID != luid || p.Bits() > dst.Bits() {
			continue
		}
		if best == nil || p.Bits() > best.DestinationPrefix.Prefix().Bits() || p.Bits() == best.DestinationPrefix.Prefix().Bits() && r.Metric < best.Metric {
			best = r
		}
	}
	if best == nil {
		return winRoute{}, false, fmt.Errorf("no local route to %v on %s", dst, spec.Interface)
	}
	if best.DestinationPrefix.Prefix() == dst {
		return winRoute{}, false, nil
	} // already installed by system; never own it
	gateway := best.NextHop.Addr()

	return winRoute{luid, dst, gateway}, true, nil
}

// Preflight configured egress independently so unplugged or otherwise
// unroutable interfaces don't invalidate other enabled rules.
func newRouteReadiness(local []interfaceState) func(RuleSpec, netip.Prefix) (string, string) {
	ifaces, ifaceErr := net.Interfaces()
	var tunnel winipcfg.LUID
	luids := map[string]winipcfg.LUID{}
	lindices := map[winipcfg.LUID]uint64{}
	for _, iface := range ifaces {
		luid, e := winipcfg.LUIDFromIndex(uint32(iface.Index))
		if e != nil {
			continue
		}
		name := strings.ToLower(iface.Name)
		if strings.HasPrefix(name, "tailnova") || strings.HasPrefix(name, "tailscale") {
			tunnel = luid
			continue
		}
		if iface.Flags&net.FlagUp != 0 && iface.Flags&net.FlagLoopback == 0 {
			luids[iface.Name] = luid
			lindices[luid] = uint64(iface.Index)
		}
	}
	old, journalErr := loadWinRoutes()
	tables := map[bool][]winipcfg.MibIPforwardRow2{}
	failures := map[bool]error{}
	metricCache := map[bool]map[winipcfg.LUID]uint64{true: {}, false: {}}
	return func(spec RuleSpec, dst netip.Prefix) (string, string) {
		if ifaceErr != nil {
			return "interface", ""
		}
		v4 := dst.Addr().Is4()
		rows, loaded := tables[v4]
		if !loaded {
			family := winipcfg.AddressFamily(windows.AF_INET6)
			if v4 {
				family = winipcfg.AddressFamily(windows.AF_INET)
			}
			rows, failures[v4] = winipcfg.GetIPForwardTable2(family)
			tables[v4] = rows
		}
		if failures[v4] != nil {
			return "route", ""
		}
		if spec.Interface != "system" {
			luid := luids[spec.Interface]
			if luid == 0 {
				return "interface", ""
			}
			if journalErr != nil {
				return "error", ""
			}
			if _, _, e := selectWinRoute(spec, dst, luid, tunnel, old, rows); e != nil {
				return "route", ""
			}
			return "", spec.Interface
		}
		var candidates []nativeRoute
		metrics := metricCache[v4]
		family := winipcfg.AddressFamily(windows.AF_INET6)
		if v4 {
			family = winipcfg.AddressFamily(windows.AF_INET)
		}
		for _, r := range rows {
			p := r.DestinationPrefix.Prefix()
			if r.InterfaceLUID == tunnel || !p.IsValid() || !p.Overlaps(dst) {
				continue
			}
			if r.Metric == ownedMetric && r.Protocol == winipcfg.RouteProtocolNetMgmt {
				if slices.Contains(old, winRoute{r.InterfaceLUID, p, r.NextHop.Addr()}) {
					continue
				}
			}
			metric, ok := metrics[r.InterfaceLUID]
			if !ok {
				iface, e := r.InterfaceLUID.IPInterface(family)
				if e != nil {
					return "route", ""
				}
				metric = uint64(iface.Metric)
				metrics[r.InterfaceLUID] = metric
			}
			candidates = append(candidates, nativeRoute{prefix: p, index: lindices[r.InterfaceLUID], metric: metric + uint64(r.Metric)})
		}
		reason, device := resolveSystemEgress(spec, dst, candidates, local)
		if reason == "" && spec.LocalNetwork != "" {
			if journalErr != nil {
				return "error", ""
			}
			if _, _, e := selectWinRoute(spec, dst, luids[device], tunnel, old, rows); e != nil {
				return "route", ""
			}
		}
		return reason, device
	}
}

// Reconcile an exact journal of native routes; never delete routes not created
// by TailNova. Cleanup is performed before startup/stop and on any failure.
func ApplyWindows(rules []RuleSpec, tunnel uint64) error {
	old, e := loadWinRoutes()
	if e != nil {
		return e
	}
	normalized, _, e := Normalize(rules, "windows")
	if e != nil {
		return e
	}
	var planned []winRoute
	var plan func(RuleSpec) (winRoute, bool, error)
	for _, spec := range normalized {
		if !spec.Enabled || spec.Interface == "system" {
			continue
		}
		if plan == nil {
			plan = newWinRoutePlanner(winipcfg.LUID(tunnel), old)
		}
		r, needed, e := plan(spec)
		if e != nil {
			return e
		}
		if needed {
			planned = append(planned, r)
		}
	}
	var kept []winRoute
	for i, r := range old {
		if slices.Contains(planned, r) {
			if installed, e := r.LUID.Route(r.Destination, r.Gateway); e == nil && installed.Metric == ownedMetric && installed.Protocol == winipcfg.RouteProtocolNetMgmt {
				kept = append(kept, r)
				continue
			}
		}
		if e = r.remove(); e != nil {
			_ = saveWinRoutes(append(kept, old[i:]...))
			return e
		}
	}
	if !slices.Equal(old, kept) {
		if e = saveWinRoutes(kept); e != nil {
			return e
		}
	}
	for _, r := range planned {
		if slices.Contains(kept, r) {
			continue
		}
		if e = saveWinRoutes(append(kept, r)); e != nil {
			return e
		}
		pending, createErr := r.create()
		if createErr != nil {
			if !pending {
				createErr = errors.Join(createErr, saveWinRoutes(kept))
			}
			return createErr
		}
		kept = append(kept, r)
	}
	return nil
}

type WinFirewallSpec struct {
	Destination netip.Prefix
	LUID        uint64
}
type WinFirewallPlan struct {
	Sequence uint64
	Routes   []netip.Prefix
	Fixed    []WinFirewallSpec
}

func WindowsFixedSpecs(specs []RuleSpec) ([]WinFirewallSpec, error) {
	var out []WinFirewallSpec
	if !slices.ContainsFunc(specs, func(r RuleSpec) bool { return r.Enabled && r.Interface != "system" }) {
		return nil, nil
	}
	ifaces, e := net.Interfaces()
	if e != nil {
		return nil, e
	}
	for _, r := range specs {
		if !r.Enabled || r.Interface == "system" {
			continue
		}
		dst, e := netip.ParsePrefix(r.Destination)
		if e != nil {
			return nil, e
		}
		var found bool
		for _, iface := range ifaces {
			if iface.Name != r.Interface || iface.Flags&net.FlagUp == 0 {
				continue
			}
			luid, e := winipcfg.LUIDFromIndex(uint32(iface.Index))
			if e != nil {
				return nil, e
			}
			out = append(out, WinFirewallSpec{dst, uint64(luid)})
			found = true
			break
		}
		if !found {
			return nil, fmt.Errorf("bypass interface changed: %s", r.Interface)
		}
	}
	return out, nil
}
