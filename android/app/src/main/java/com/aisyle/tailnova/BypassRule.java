// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import java.net.InetAddress;
import java.util.List;

/** Immutable rule definition. The core is authoritative for normalization and overlaps. */
final class BypassRule {
	final boolean enabled;
	final String name, destination, device, subnet, protocol, ports, when;

	BypassRule(boolean enabled, String name, String destination, String device, String subnet,
			String protocol, String ports, String when) {
		this.enabled = enabled;
		this.name = name.trim();
		this.destination = destination.trim();
		this.device = device.trim();
		this.subnet = subnet.trim();
		this.protocol = protocol;
		this.ports = ports.trim().replace('，', ',');
		this.when = when;
	}

	static BypassRule create() {
		return new BypassRule(true, "", "", "", "", "all", "*", "core");
	}
	BypassRule enabled(boolean value) {
		return new BypassRule(value, name, destination, device, subnet, protocol, ports, when);
	}
	boolean sameDefinition(BypassRule other) {
		return name.equals(other.name) && destination.equals(other.destination)
				&& device.equals(other.device) && subnet.equals(other.subnet)
				&& protocol.equals(other.protocol) && ports.equals(other.ports) && when.equals(other.when);
	}

	static boolean network(String text) {
		String[] parts = text.trim().split("/", -1);
		if (parts.length > 2) return false;
		String address = parts[0];
		try {
			byte[] bytes;
			if (address.contains(":")) {
				if (!address.matches("[0-9a-fA-F:.]+")) return false;
				bytes = InetAddress.getByName(address).getAddress();
				if (bytes.length != 16) return false;
			} else {
				String[] octets = address.split("\\.", -1);
				if (octets.length != 4) return false;
				bytes = new byte[4];
				for (int i = 0; i < 4; i++) {
					if (!octets[i].matches("0|[1-9][0-9]{0,2}")) return false;
					int value = Integer.parseInt(octets[i]);
					if (value > 255) return false;
					bytes[i] = (byte) value;
				}
			}
			if (parts.length == 1) return true;
			if (!parts[1].matches("[1-9][0-9]{0,2}")) return false;
			int prefix = Integer.parseInt(parts[1]);
			if (prefix > bytes.length * 8) return false;
			for (int i = prefix; i < bytes.length * 8; i++)
				if ((bytes[i / 8] & (1 << (7 - i % 8))) != 0) return false;
			return true;
		} catch (Exception e) {
			return false;
		}
	}

	enum InvalidField { NONE, NAME, DESTINATION, DEVICE, SCOPE, PROTOCOL, PORTS, WHEN }

	InvalidField invalidField() {
		if (name.codePointCount(0, name.length()) > 32 || name.codePoints().anyMatch(Character::isISOControl))
			return InvalidField.NAME;
		if (!network(destination)) return InvalidField.DESTINATION;
		if (!device.equals("system") && !device.matches("[a-zA-Z][a-zA-Z0-9._-]{0,14}")) return InvalidField.DEVICE;
		if (!subnet.isEmpty() && !network(subnet)) return InvalidField.SCOPE;
		if (!List.of("all", "tcp", "udp", "both", "icmp").contains(protocol)) return InvalidField.PROTOCOL;
		if (!when.equals("core") && !when.equals("exit")) return InvalidField.WHEN;
		if (ports.equals("*")) return InvalidField.NONE;
		if (protocol.equals("all") || protocol.equals("icmp")) return InvalidField.PORTS;
		String[] ranges = ports.split(",", -1);
		if (ranges.length > 32) return InvalidField.PORTS;
		for (String range : ranges) {
			String[] bounds = range.trim().split("-", -1);
			if (bounds.length > 2) return InvalidField.PORTS;
			int previous = 0;
			for (String bound : bounds) {
				String token = bound.trim();
				if (!token.matches("[1-9][0-9]{0,4}")) return InvalidField.PORTS;
				int value = Integer.parseInt(token);
				if (value > 65535 || value < previous) return InvalidField.PORTS;
				previous = value;
			}
		}
		return InvalidField.NONE;
	}
	boolean validFields() { return invalidField() == InvalidField.NONE; }
}
