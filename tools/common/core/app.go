// SPDX-License-Identifier: BSD-3-Clause
package hostinfo

// Advertise private text protocol support using existing control metadata.
// No active discovery, broadcast, ping or background scan is needed.
func init() { SetApp("tailnova-v1") }
