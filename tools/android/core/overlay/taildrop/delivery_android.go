// SPDX-License-Identifier: BSD-3-Clause
package taildrop

import (
	"net"
	"time"
)

// Only private queues need a pull. The supervisor coalesces hints and
// rechecks the queue after downtime, so delivery never depends on this IPC.
func notifyPrivateDelivery() {
	until := time.Now().Add(100 * time.Millisecond)
	c, err := net.DialTimeout("unixpacket", "/data/adb/tailscale/run/guard.sock", time.Until(until))
	if err != nil {
		return
	}
	defer c.Close()
	c.SetDeadline(until)
	// TN guard protocol v1, Delivery, no argument (little-endian arm64).
	c.Write([]byte{1, 0, 0, 0, 3, 0, 0, 0, 0, 0, 0, 0})
}
