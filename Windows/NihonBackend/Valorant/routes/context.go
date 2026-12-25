package routes

import (
	"encoding/json"
	"fmt"
	"io"
	"net/http"
	"os"
	"strings"

	"nihon/backend/Valorant/responses"
	"nihon/backend/Valorant/state"
)

// CallerHeader carries the PUUID of the game window that sent a request.
const CallerHeader = "X-Nihon-Puuid"

type request struct {
	s *state.State
	w http.ResponseWriter
	r *http.Request
	p string
	a state.Account // the player this request is about
}

func (q *request) send(payload any) {
	if os.Getenv("NIHON_CHAT_TRACE") == "1" && strings.HasPrefix(q.p, "/parties/") && !strings.HasSuffix(q.p, "/customgameconfigs") {
		raw, _ := json.Marshal(payload)
		fmt.Printf("[PARTY] %s %s (caller=%s)\n  res: %s\n", q.r.Method, q.p, q.a.PUUID, string(raw))
	}
	responses.JSON(q.w, http.StatusOK, payload)
}

// Body decodes whatever object the client sent; never nil.
func Body(r *http.Request) map[string]any {
	out := map[string]any{}
	raw, _ := io.ReadAll(io.LimitReader(r.Body, 8<<20))
	if os.Getenv("NIHON_CHAT_TRACE") == "1" && strings.HasPrefix(r.URL.Path, "/parties/") && len(raw) > 0 {
		fmt.Printf("[PARTY] %s %s req: %s\n", r.Method, r.URL.Path, strings.TrimSpace(string(raw)))
	}
	if json.Unmarshal(raw, &out) != nil || out == nil {
		return map[string]any{}
	}
	return out
}

// Str returns the first non-empty string among keys.
func Str(body map[string]any, keys ...string) string {
	for _, k := range keys {
		if v, _ := body[k].(string); v != "" {
			return v
		}
	}
	return ""
}

// after returns what follows marker in the path, without slashes.
func after(p, marker string) string {
	_, rest, _ := strings.Cut(p, marker)
	return strings.Trim(rest, "/")
}
