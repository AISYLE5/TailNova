// SPDX-License-Identifier: BSD-3-Clause
package cli

import (
	"bytes"
	"context"
	"encoding/json"
	"fmt"
	"io"
	"net/http"

	"tailscale.com/tnstate"
)

func tnPref(ctx context.Context, args []string) error {
	if len(args) != 4 {
		return fmt.Errorf("want account session key value")
	}
	req := tnstate.PreferenceRequest{Account: args[0], Session: args[1], Key: args[2], Value: args[3]}
	return tnAccountRequest(ctx, "tailnova-prefs", req)
}
func tnLogout(ctx context.Context, args []string) error {
	if len(args) != 2 {
		return fmt.Errorf("want account session")
	}
	return tnAccountRequest(ctx, "tailnova-logout", map[string]string{"account": args[0], "session": args[1]})
}
func tnAccountRequest(ctx context.Context, endpoint string, req any) error {
	body, err := json.Marshal(req)
	if err != nil {
		return err
	}
	r, err := http.NewRequestWithContext(ctx, http.MethodPost, "http://local-tailscaled.sock/localapi/v0/"+endpoint, bytes.NewReader(body))
	if err != nil {
		return err
	}
	r.Header.Set("Content-Type", "application/json")
	res, err := localClient.DoLocalRequest(r)
	if err != nil {
		return err
	}
	defer res.Body.Close()
	if res.StatusCode != http.StatusOK {
		b, _ := io.ReadAll(io.LimitReader(res.Body, 4096))
		return fmt.Errorf("core preference rejected (%d): %s", res.StatusCode, b)
	}
	return nil
}
