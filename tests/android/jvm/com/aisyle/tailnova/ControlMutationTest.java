// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import static com.aisyle.tailnova.TestSupport.check;

public final class ControlMutationTest {
	public static void main(String[] args) {
		ControlMutation m = new ControlMutation();
		check(!m.active() && !m.shown("dns", false), "initial confirmed state");
		check(m.begin("dns", true), "begin");
		check(m.active() && m.shown("dns", false) && !m.shown("routes", false), "optimistic state only for edited switch");
		check(!m.begin("routes", true), "serialize pending writes");
		check(m.shown("dns", false), "stale status must not revert pending animation");
		m.clear();
		check(!m.active() && m.shown("dns", true), "confirmed success");
		check(m.begin("dns", false) && !m.shown("dns", true), "optimistic off");
		m.clear();
		check(m.shown("dns", true), "failed operation rolls back to confirmed");
		check(m.begin("exit-node", null) && m.shown("dns", true), "non-switch operation does not change other switches");
		System.out.println("PASS ControlMutation");
	}
}
