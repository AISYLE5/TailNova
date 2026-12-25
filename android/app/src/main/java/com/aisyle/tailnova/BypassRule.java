// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import java.util.ArrayList;
import java.util.List;

/** One editor row can represent multiple kernel port selectors. */
final class BypassRule {
	final boolean enabled;
	final String destination, device, subnet, protocol, ports;

	BypassRule(String destination, String device, String subnet, String protocol, String ports) {
		this(destination, device, subnet, protocol, ports, true);
	}

	BypassRule(String destination, String device, String subnet, String protocol, String ports, boolean enabled) {
		this.enabled = enabled;
		this.destination = destination.trim();
		this.device = device.trim();
		this.subnet = subnet.trim();
		this.protocol = protocol;
		this.ports = ports.trim().replace('，', ',').replaceAll("\\s*,\\s*", ",");
	}

	static boolean paused(String config) {
		return config.equals("paused") || config.startsWith("paused\n") || config.startsWith("paused\r\n");
	}

	static String config(String rows, boolean paused) {
		return paused && !rows.isEmpty() ? "paused\n" + rows : rows;
	}

	BypassRule enabled(boolean value) {
		return new BypassRule(destination, device, subnet, protocol, ports, value);
	}

	static List<String> lines(String config) {
		if (paused(config)) config = config.substring("paused".length());
		List<String> result = new ArrayList<>();
		for (String line : config.split("\n")) {
			if (!line.trim().isEmpty()) result.add(line.trim());
		}
		return result;
	}

	static BypassRule from(String line) {
		String[] fields = line.split("\\s+");
		boolean enabled = !fields[0].equals("off");
		if (!enabled) fields = java.util.Arrays.copyOfRange(fields, 1, fields.length);
		if (fields.length != 4) return new BypassRule(line, "", "", "tcp", "");
		String[] via = fields[1].split("@", 2);
		return new BypassRule(fields[0], via[0], via.length == 2 ? via[1] : "", fields[2], fields[3], enabled);
	}

	boolean sameDefinition(BypassRule other) {
		return destination.equals(other.destination) && device.equals(other.device)
				&& subnet.equals(other.subnet) && protocol.equals(other.protocol) && ports.equals(other.ports);
	}

	String via() {
		return device + (subnet.isEmpty() ? "" : "@" + subnet);
	}

	enum InvalidField { NONE, DESTINATION, DEVICE, SCOPE, PROTOCOL, PORTS }

	// The module validates networks, reserved ports and conflicts across rows.
	InvalidField invalidField() {
		if (!destination.matches("[0-9./]+")) return InvalidField.DESTINATION;
		if (!device.matches("[a-zA-Z][a-zA-Z0-9._-]{0,14}")) return InvalidField.DEVICE;
		if (!subnet.matches("[0-9./]*")) return InvalidField.SCOPE;
		if (!"tcp".equals(protocol) && !"udp".equals(protocol)) return InvalidField.PROTOCOL;
		if (!ports.matches("[0-9]{1,5}(,[0-9]{1,5}){0,31}")) return InvalidField.PORTS;
		return InvalidField.NONE;
	}

	boolean validFields() { return invalidField() == InvalidField.NONE; }
	/** Build a candidate configuration without changing the list on a failed save. */
	static String changed(List<String> original, int index, BypassRule replacement) {
		List<String> next = new ArrayList<>(original);
		if (replacement == null) {
			next.remove(index);
		} else {
			if (!replacement.validFields()) throw new IllegalArgumentException("Invalid rule fields");
			String line = (replacement.enabled ? "" : "off ") + replacement.destination + " " + replacement.via() + " "
					+ replacement.protocol + " " + replacement.ports;
			if (index == -1) next.add(line);
			else next.set(index, line);
		}
		return String.join("\n", next);
	}
}
