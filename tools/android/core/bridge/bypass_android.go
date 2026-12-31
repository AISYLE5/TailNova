// SPDX-License-Identifier: BSD-3-Clause
package bridge

import (
	"errors"
	"net/netip"
)

func (s *service) bypassChanged() <-chan struct{} { return s.policyState.watch() }
func (s *service) bypassVersion() (string, uint64) {
	if s == nil {
		return "", 0
	}
	v := s.policyState.snapshot()
	return v.Scope, v.Generation
}
func (s *service) publishBypass(v result, err error) result { return s.policyState.publish(v, err) }
func (s *service) bypassCommand(args []string) (result, error) {
	if len(args) == 0 {
		return result{}, errors.New("invalid policy")
	}
	var op string
	switch len(args) {
	case 1:
		op = "show"
	case 2:
		if args[1] != "interfaces" {
			return result{}, errors.New("invalid policy")
		}
		op = "interfaces"
	case 5:
		op = "set"
	default:
		return result{}, errors.New("invalid policy")
	}
	if s == nil {
		if op != "show" {
			return result{}, errors.New("bypass core unavailable")
		}
		v, err := runWithEnvironment(home, "/data/misc/net/rt_tables", []string{"show"}, nil, policyEnvironment{})
		v.OK = err == nil
		return v, err
	}
	s.policyWork.Lock()
	defer s.policyWork.Unlock()
	env := s.policyEnvironment()
	env.Current = s.policyEnvironment
	env.Commit = s.lb.TailNovaBypassCommit
	if op == "show" || op == "interfaces" {
		v := s.policyState.snapshot()
		if v.Generation == 0 || v.Scope != env.Profile || v.Session != env.Session {
			next, err := runWithEnvironment(home, "/data/misc/net/rt_tables", []string{"sync"}, &s.policyCache, env)
			v = s.publishBypass(next, err)
		}
		if op == "interfaces" {
			v.Links = policyLinks()
		}
		v.OK = true
		return v, nil
	}
	args[0] = "set"
	v, err := runWithEnvironment(home, "/data/misc/net/rt_tables", args, &s.policyCache, env)
	if err != nil {
		select {
		case s.policySync <- struct{}{}:
		default:
		}
		return v, err
	}
	if now := s.policyEnvironment(); now.Session != v.Session || now.Profile != v.Scope {
		v.OK = true
		select {
		case s.policySync <- struct{}{}:
		default:
		}
		return v, nil
	}
	return s.publishBypass(v, nil), nil
}

func (s *service) bypassRouteRelevant(prefixes []netip.Prefix) bool {
	return s.policyState.relevant(prefixes)
}
