package responses

import (
	"embed"
	"net/http"
	"os"
	"path/filepath"
	"strings"
)

//go:embed *.json
var embedded embed.FS

func Load(name string) []byte {
	if exe, err := os.Executable(); err == nil {
		diskPath := filepath.Join(filepath.Dir(exe), "responses", name)
		if raw, err := os.ReadFile(diskPath); err == nil && len(raw) > 0 {
			return raw
		}
	}
	if raw, err := embedded.ReadFile(name); err == nil {
		return raw
	}
	return []byte("{}")
}

func Render(name string, vars map[string]string) []byte {
	text := string(Load(name))
	for k, v := range vars {
		text = strings.ReplaceAll(text, "{{"+k+"}}", v)
	}
	return []byte(text)
}

func Write(w http.ResponseWriter, status int, name string, vars map[string]string) {
	body := Render(name, vars)
	w.Header().Set("Content-Type", "application/json; charset=utf-8")
	w.WriteHeader(status)
	_, _ = w.Write(body)
}
