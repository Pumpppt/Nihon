// Package responses holds every response body as a JSON file.
//
// A file placed in a "responses" folder next to the executable overrides the
// embedded one. Placeholders: "{{KEY}}" (the whole string) becomes the value
// with its own type, {{KEY}} inside a longer string is inserted as text.
package responses

import (
	"embed"
	"encoding/json"
	"io/fs"
	"net/http"
	"os"
	"path"
	"path/filepath"
	"regexp"
	"strconv"
	"strings"
)

//go:embed account auth catalog chat client common config content contracts party player store tables
var embedded embed.FS

var placeholder = regexp.MustCompile(`"\{\{[A-Z]+\}\}"|\{\{[A-Z]+\}\}`)

func diskDir() string {
	exe, err := os.Executable()
	if err != nil {
		return ""
	}
	return filepath.Join(filepath.Dir(exe), "responses")
}

// Load returns a response file, or "{}" when it does not exist.
func Load(name string) []byte {
	if dir := diskDir(); dir != "" {
		if raw, err := os.ReadFile(filepath.Join(dir, filepath.FromSlash(name))); err == nil && len(raw) > 0 {
			return raw
		}
	}
	if raw, err := embedded.ReadFile(name); err == nil {
		return raw
	}
	return []byte("{}")
}

// List returns the embedded JSON files of one folder, in name order.
func List(dir string) []string {
	entries, err := fs.ReadDir(embedded, dir)
	if err != nil {
		return nil
	}
	var out []string
	for _, e := range entries {
		if !e.IsDir() && strings.HasSuffix(e.Name(), ".json") {
			out = append(out, path.Join(dir, e.Name()))
		}
	}
	return out
}

// Render fills the placeholders of a file. Values are always JSON-escaped.
func Render(name string, vars map[string]any) []byte {
	return placeholder.ReplaceAllFunc(Load(name), func(m []byte) []byte {
		quoted := m[0] == '"'
		key := strings.Trim(string(m), `"{}`)
		v, ok := vars[key]
		if !ok {
			return m
		}
		if quoted {
			b, _ := json.Marshal(v)
			return b
		}
		text, isText := v.(string)
		if !isText {
			b, _ := json.Marshal(v)
			text = string(b)
		}
		b, _ := json.Marshal(text)
		return b[1 : len(b)-1]
	})
}

// Decode renders a file and parses it into out.
func Decode(name string, vars map[string]any, out any) error {
	return json.Unmarshal(Render(name, vars), out)
}

// Send writes raw JSON bytes.
func Send(w http.ResponseWriter, status int, body []byte) {
	w.Header().Set("Content-Type", "application/json; charset=utf-8")
	w.Header().Set("Content-Length", strconv.Itoa(len(body)))
	w.WriteHeader(status)
	_, _ = w.Write(body)
}

// Write renders a file and sends it.
func Write(w http.ResponseWriter, status int, name string, vars map[string]any) {
	Send(w, status, Render(name, vars))
}

// JSON sends a value built in code (live data such as parties or friends).
func JSON(w http.ResponseWriter, status int, payload any) {
	body, err := json.Marshal(payload)
	if err != nil {
		Send(w, http.StatusOK, []byte("{}"))
		return
	}
	Send(w, status, body)
}

// Route maps a request path to a response file.
type Route struct {
	Path     string `json:"path"`
	File     string `json:"file"`
	Status   int    `json:"status"`
	Category string `json:"category"`
}

// Table is an ordered route list. A trailing * in a path means prefix.
type Table []Route

func LoadTable(name string) Table {
	var t Table
	_ = json.Unmarshal(Load(name), &t)
	return t
}

// Match prefers an exact path, then the first matching prefix.
func (t Table) Match(p string) (Route, bool) {
	for _, r := range t {
		if r.Path == p {
			return r, true
		}
	}
	for _, r := range t {
		if prefix, ok := strings.CutSuffix(r.Path, "*"); ok && strings.HasPrefix(p, prefix) {
			return r, true
		}
	}
	return Route{}, false
}
