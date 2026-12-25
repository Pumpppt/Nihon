package remoting

import (
	"bytes"
	"encoding/base64"
	"encoding/json"
	"fmt"
	"io"
	"net/http"
	"os"
	"strings"

	"nihon/backend/Valorant/state"
)

var usernameKeys = []string{"username", "userName", "login"}

// peekBody reads the body and puts it back for the handler.
func peekBody(r *http.Request) []byte {
	if r.Body == nil {
		return nil
	}
	raw, _ := io.ReadAll(io.LimitReader(r.Body, 8<<20))
	r.Body = io.NopCloser(bytes.NewReader(raw))
	return raw
}

func pick(get func(string) string) string {
	for _, k := range usernameKeys {
		if v := strings.TrimSpace(get(k)); v != "" {
			return v
		}
	}
	return ""
}

// sentUsername finds the username a request carries, if any. game_name is not
// read here: in friend and invite requests it names somebody else.
func sentUsername(r *http.Request) string {
	if user, _, ok := r.BasicAuth(); ok && user != "" && user != "riot" {
		return user
	}
	query := r.URL.Query()
	if v := pick(query.Get); v != "" {
		return v
	}
	if v := pick(func(k string) string { return r.Header.Get("X-" + k) }); v != "" {
		return v
	}
	var body map[string]any
	if json.Unmarshal(peekBody(r), &body) == nil {
		if v := pick(func(k string) string { s, _ := body[k].(string); return s }); v != "" {
			return v
		}
	}
	return tokenUsername(r.Header.Get("Authorization"))
}

// tokenUsername reads a username from a token made by the game itself.
func tokenUsername(header string) string {
	parts := strings.Split(strings.TrimPrefix(header, "Bearer "), ".")
	if len(parts) != 3 {
		return ""
	}
	raw, err := base64.RawURLEncoding.DecodeString(strings.TrimRight(parts[1], "="))
	var claims map[string]any
	if err != nil || json.Unmarshal(raw, &claims) != nil {
		return ""
	}
	get := func(k string) string { s, _ := claims[k].(string); return s }
	if v := pick(get); v != "" {
		return v
	}
	// Riot/Nihon access tokens carry an "acct" block where "sub" is always a PUUID.
	if _, hasAcct := claims["acct"]; hasAcct {
		return ""
	}
	if sub := get("sub"); sub != "" && !state.IsID(sub) {
		return sub
	}
	return ""
}

// traceRequest prints what the game sends when NIHON_TRACE=1.
func traceRequest(r *http.Request) {
	if os.Getenv("NIHON_TRACE") != "1" {
		return
	}
	body := peekBody(r)
	fmt.Printf("[REQ] %s %s\n  headers: %v\n  body: %.2000s\n", r.Method, r.URL.RequestURI(), r.Header, body)
}
