package cli

import (
	"errors"
	"strings"
	"testing"
)

func TestTailNovaStateAuthStream(t *testing.T) {
	good := `{"BackendState":"NeedsLogin","AuthURL":"https://example.invalid/authorize/test","QR":"ignored"}
{"AuthURL":"https://example.invalid/authorize/test"} {"BackendState":"Running"}`
	calls := 0
	if err := tnLoginStream(strings.NewReader(good), func(url string) error {
		calls++
		if url != "https://example.invalid/authorize/test" {
			t.Fatal("wrong target")
		}
		return nil
	}); err != nil || calls != 1 {
		t.Fatalf("opens=%d error=%v", calls, err)
	}
	for _, s := range []string{`{"AuthURL":"file:///tmp/example"}`, `{"AuthURL":"https://user@example.invalid/a"}`, `{"Error":"unavailable"}`, `{"AuthURL":`} {
		if tnLoginStream(strings.NewReader(s), func(string) error { t.Fatal("browser must not open"); return nil }) == nil {
			t.Fatal("accepted invalid result")
		}
	}
	if tnLoginStream(strings.NewReader(good), func(string) error { return errors.New("browser unavailable") }) == nil {
		t.Fatal("browser failure hidden")
	}
}
