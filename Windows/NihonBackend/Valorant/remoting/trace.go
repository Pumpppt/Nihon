package remoting

import (
	"bytes"
	"fmt"
	"io"
	"net/http"
	"os"
	"strings"
)

type traceWriter struct {
	http.ResponseWriter
	body bytes.Buffer
}

func (t *traceWriter) Write(b []byte) (int, error) {
	t.body.Write(b)
	return t.ResponseWriter.Write(b)
}

// traced prints chat traffic when NIHON_CHAT_TRACE=1.
func (srv *Server) traced(w http.ResponseWriter, r *http.Request) (int, bool) {
	p := r.URL.Path
	if os.Getenv("NIHON_CHAT_TRACE") != "1" || !strings.HasPrefix(p, "/chat/") {
		return srv.handleHTTP(w, r)
	}
	req, err := io.ReadAll(r.Body)
	if err != nil {
		fmt.Printf("[CHAT] read %s: %v\n", p, err)
	}
	r.Body = io.NopCloser(bytes.NewReader(req))
	tw := &traceWriter{ResponseWriter: w}
	defer func() {
		fmt.Printf("[CHAT] %s %s\n  req: %s\n  res: %s\n", r.Method, r.URL.RequestURI(), req, tw.body.String())
	}()
	return srv.handleHTTP(tw, r)
}
