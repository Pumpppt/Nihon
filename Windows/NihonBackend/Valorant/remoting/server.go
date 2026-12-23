package remoting

import (
	"bufio"
	"bytes"
	"crypto/rand"
	"crypto/rsa"
	"crypto/sha1"
	"crypto/tls"
	"crypto/x509"
	"crypto/x509/pkix"
	"encoding/base64"
	"encoding/binary"
	"encoding/json"
	"encoding/pem"
	"fmt"
	"io"
	"math/big"
	"net"
	"net/http"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"time"

	"nihon/backend/Valorant/routes"
	"nihon/backend/Valorant/state"
)

const wsMagicGUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"

type Server struct {
	State         *state.State
	wampMu        sync.RWMutex
	wampClients   map[*wampClient]struct{}
	chatMu        sync.Mutex
	chatMessages  map[string][]map[string]any // per player
	chatMsgSeq    int64
	conversations map[string]map[string]map[string]any // player -> cid
	meState       map[string]map[string]any
	socialPushMu  sync.Mutex
	idMu          sync.Mutex
	idByPID       map[uint32]string
}

func NewServer(s *state.State) *Server {
	srv := &Server{
		State:         s,
		wampClients:   map[*wampClient]struct{}{},
		conversations: map[string]map[string]map[string]any{},
		chatMessages:  map[string][]map[string]any{},
		meState:       map[string]map[string]any{},
		idByPID:       map[uint32]string{},
	}
	routes.OnPartyChange = srv.partyChanged
	return srv
}

func loadOrCreateLocalCA() (*x509.Certificate, *rsa.PrivateKey, []byte, string, error) {
	baseDir := os.Getenv("LOCALAPPDATA")
	if baseDir == "" {
		baseDir = os.TempDir()
	}
	caDir := filepath.Join(baseDir, "Nihon")
	_ = os.MkdirAll(caDir, 0o755)
	certPath := filepath.Join(caDir, "nihon-local-ca.crt")
	keyPath := filepath.Join(caDir, "nihon-local-ca.key")

	if certPEM, err := os.ReadFile(certPath); err == nil {
		if keyPEM, err := os.ReadFile(keyPath); err == nil {
			cb, _ := pem.Decode(certPEM)
			kb, _ := pem.Decode(keyPEM)
			if cb != nil && kb != nil {
				caCert, err1 := x509.ParseCertificate(cb.Bytes)
				caKey, err2 := x509.ParsePKCS1PrivateKey(kb.Bytes)
				if err1 == nil && err2 == nil && time.Now().Before(caCert.NotAfter) {
					return caCert, caKey, cb.Bytes, certPath, nil
				}
			}
		}
	}

	caKey, err := rsa.GenerateKey(rand.Reader, 2048)
	if err != nil {
		return nil, nil, nil, "", err
	}
	serial, _ := rand.Int(rand.Reader, new(big.Int).Lsh(big.NewInt(1), 128))
	caTmpl := &x509.Certificate{
		SerialNumber:          serial,
		Subject:               pkix.Name{CommonName: "Nihon Local Dev CA", Organization: []string{"Nihon"}},
		NotBefore:             time.Now().Add(-24 * time.Hour),
		NotAfter:              time.Now().Add(10 * 365 * 24 * time.Hour),
		KeyUsage:              x509.KeyUsageCertSign | x509.KeyUsageCRLSign | x509.KeyUsageDigitalSignature,
		BasicConstraintsValid: true,
		IsCA:                  true,
	}
	caDER, err := x509.CreateCertificate(rand.Reader, caTmpl, caTmpl, &caKey.PublicKey, caKey)
	if err != nil {
		return nil, nil, nil, "", err
	}
	caCert, err := x509.ParseCertificate(caDER)
	if err != nil {
		return nil, nil, nil, "", err
	}
	_ = os.WriteFile(certPath, pem.EncodeToMemory(&pem.Block{Type: "CERTIFICATE", Bytes: caDER}), 0o644)
	_ = os.WriteFile(keyPath, pem.EncodeToMemory(&pem.Block{Type: "RSA PRIVATE KEY", Bytes: x509.MarshalPKCS1PrivateKey(caKey)}), 0o600)
	return caCert, caKey, caDER, certPath, nil
}

func makeSelfSignedLocalCert() (tls.Certificate, string, error) {
	caCert, caKey, caDER, caPath, err := loadOrCreateLocalCA()
	if err != nil {
		return tls.Certificate{}, "", err
	}
	key, err := rsa.GenerateKey(rand.Reader, 2048)
	if err != nil {
		return tls.Certificate{}, "", err
	}
	serial, _ := rand.Int(rand.Reader, new(big.Int).Lsh(big.NewInt(1), 128))
	tmpl := &x509.Certificate{
		SerialNumber: serial,
		Subject:      pkix.Name{CommonName: "127.0.0.1", Organization: []string{"Nihon"}},
		NotBefore:    time.Now().Add(-24 * time.Hour),
		NotAfter:     time.Now().Add(365 * 24 * time.Hour),
		KeyUsage:     x509.KeyUsageDigitalSignature | x509.KeyUsageKeyEncipherment,
		ExtKeyUsage:  []x509.ExtKeyUsage{x509.ExtKeyUsageServerAuth},
		IPAddresses:  []net.IP{net.ParseIP("127.0.0.1")},
		DNSNames:     []string{"localhost"},
	}
	der, err := x509.CreateCertificate(rand.Reader, tmpl, caCert, &key.PublicKey, caKey)
	if err != nil {
		return tls.Certificate{}, "", err
	}
	return tls.Certificate{
		Certificate: [][]byte{der, caDER},
		PrivateKey:  key,
	}, caPath, nil
}

type peekConn struct {
	net.Conn
	r *bufio.Reader
}

func (c *peekConn) Read(p []byte) (int, error) {
	return c.r.Read(p)
}

type autoTLSListener struct {
	net.Listener
	tlsCfg *tls.Config
}

func (l *autoTLSListener) Accept() (net.Conn, error) {
	raw, err := l.Listener.Accept()
	if err != nil {
		return nil, err
	}
	br := bufio.NewReader(raw)
	b, err := br.Peek(1)
	pc := &peekConn{Conn: raw, r: br}
	if err == nil && len(b) == 1 && b[0] == 0x16 {
		return tls.Server(pc, l.tlsCfg), nil
	}
	return pc, nil
}

func (srv *Server) Start(port int, onLog func(method, url string, status int, found bool)) (int, error) {
	cert, caPath, err := makeSelfSignedLocalCert()
	if err != nil {
		return -1, err
	}
	if caPath != "" {
		fmt.Printf("[VALORANT] Local CA cert: %s\n", caPath)
	}
	rawLn, err := net.Listen("tcp", fmt.Sprintf("127.0.0.1:%d", port))
	if err != nil {
		return -1, err
	}
	tlsCfg := &tls.Config{
		Certificates: []tls.Certificate{cert},
		MinVersion:   tls.VersionTLS12,
		MaxVersion:   tls.VersionTLS12,
		CipherSuites: []uint16{
			tls.TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256,
			tls.TLS_ECDHE_RSA_WITH_AES_256_GCM_SHA384,
			tls.TLS_ECDHE_RSA_WITH_AES_128_CBC_SHA,
			tls.TLS_ECDHE_RSA_WITH_AES_256_CBC_SHA,
			tls.TLS_RSA_WITH_AES_128_GCM_SHA256,
			tls.TLS_RSA_WITH_AES_256_GCM_SHA384,
			tls.TLS_RSA_WITH_AES_128_CBC_SHA,
			tls.TLS_RSA_WITH_AES_256_CBC_SHA,
		},
		NextProtos: []string{"http/1.1"},
	}
	ln := &autoTLSListener{Listener: rawLn, tlsCfg: tlsCfg}

	httpSrv := &http.Server{
		Handler: http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
			if strings.EqualFold(r.Header.Get("Upgrade"), "websocket") {
				if onLog != nil {
					onLog("WSS", "wss://127.0.0.1"+r.URL.RequestURI(), http.StatusSwitchingProtocols, true)
				}
				srv.handleWAMPWebSocket(w, r, onLog)
				return
			}
			status, handled := srv.handleHTTP(w, r)
			if onLog != nil {
				onLog(r.Method, "remoting:"+r.URL.RequestURI(), status, handled)
			}
		}),
		ReadHeaderTimeout: 10 * time.Second,
	}

	go func() {
		_ = httpSrv.Serve(ln)
	}()

	srv.startXMPPServer(tlsCfg)
	return ln.Addr().(*net.TCPAddr).Port, nil
}

type traceWriter struct {
	http.ResponseWriter
	body bytes.Buffer
}

func (t *traceWriter) Write(b []byte) (int, error) {
	t.body.Write(b)
	return t.ResponseWriter.Write(b)
}

func (srv *Server) handleHTTP(w http.ResponseWriter, r *http.Request) (int, bool) {
	p := r.URL.Path
	if os.Getenv("NIHON_CHAT_TRACE") == "1" && strings.HasPrefix(p, "/chat/") {
		req, err := io.ReadAll(r.Body)
		if err != nil {
			fmt.Printf("[CHAT] read %s: %v\n", p, err)
		}
		r.Body = io.NopCloser(bytes.NewReader(req))
		tw := &traceWriter{ResponseWriter: w}
		w = tw
		defer func() {
			fmt.Printf("[CHAT] %s %s\n  req: %s\n  res: %s\n", r.Method, r.URL.RequestURI(), req, tw.body.String())
		}()
	}
	if status, handled, ok := srv.handleAuthHTTP(w, r, p); ok {
		return status, handled
	}
	if status, handled, ok := srv.handleChatAndSocialHTTP(w, r, p); ok {
		return status, handled
	}
	if _, _, ok := routes.RouteHTTP(srv.State, w, r); ok {
		return http.StatusOK, true
	}
	state.WriteJSON(w, http.StatusOK, map[string]any{})
	return http.StatusOK, false
}

type wampClient struct {
	mu   sync.Mutex
	rw   *bufio.ReadWriter
	subs map[string]bool

	puuid string
	sent  map[string]map[string]map[string]any // guarded by socialPushMu
}

func (c *wampClient) sendJSON(v any) error {
	b, err := json.Marshal(v)
	if err != nil {
		return err
	}
	c.mu.Lock()
	err = writeWAMPFrame(c.rw.Writer, 0x1, b)
	if err == nil {
		err = c.rw.Flush()
	}
	c.mu.Unlock()
	if os.Getenv("NIHON_CHAT_TRACE") == "1" {
		if err != nil {
			fmt.Printf("[WAMP >> ERR] %v | %s\n", err, b)
		} else {
			fmt.Printf("[WAMP >>] %s\n", b)
		}
	}
	return err
}

func (srv *Server) broadcastWAMPEvent(topic, uri, eventType string, data any) {
	evt := []any{
		8,
		topic,
		map[string]any{
			"data":      data,
			"eventType": eventType,
			"uri":       uri,
		},
	}
	srv.wampMu.RLock()
	clients := make([]*wampClient, 0, len(srv.wampClients))
	for c := range srv.wampClients {
		c.mu.Lock()
		subbed := c.subs[topic]
		c.mu.Unlock()
		if subbed {
			clients = append(clients, c)
		}
	}
	srv.wampMu.RUnlock()
	for _, c := range clients {
		_ = c.sendJSON(evt)
	}
}

func (srv *Server) handleWAMPWebSocket(w http.ResponseWriter, r *http.Request, onLog func(method, url string, status int, found bool)) {
	key := r.Header.Get("Sec-WebSocket-Key")
	if key == "" {
		http.Error(w, "missing key", http.StatusBadRequest)
		return
	}
	hj, ok := w.(http.Hijacker)
	if !ok {
		http.Error(w, "no hijack", http.StatusInternalServerError)
		return
	}
	conn, rw, err := hj.Hijack()
	if err != nil {
		return
	}
	defer conn.Close()

	h := sha1.Sum([]byte(key + wsMagicGUID))
	accept := base64.StdEncoding.EncodeToString(h[:])

	proto := r.Header.Get("Sec-WebSocket-Protocol")
	if os.Getenv("NIHON_CHAT_TRACE") == "1" {
		fmt.Printf("[WAMP OPEN] uri=%s proto=%q\n", r.URL.RequestURI(), proto)
	}
	resp := "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: " + accept + "\r\n"
	if proto != "" {
		firstProto := strings.TrimSpace(strings.Split(proto, ",")[0])
		resp += "Sec-WebSocket-Protocol: " + firstProto + "\r\n"
	}
	resp += "\r\n"
	_, _ = rw.WriteString(resp)
	_ = rw.Flush()

	client := &wampClient{
		rw:    rw,
		subs:  map[string]bool{},
		puuid: srv.identify(r.RemoteAddr).puuid,
		sent:  map[string]map[string]map[string]any{},
	}
	srv.wampMu.Lock()
	srv.wampClients[client] = struct{}{}
	srv.wampMu.Unlock()
	defer func() {
		srv.wampMu.Lock()
		delete(srv.wampClients, client)
		srv.wampMu.Unlock()
		srv.pushSocialWAMPUpdates() // friends see this player go offline
	}()

	go func() {
		ticker := time.NewTicker(25 * time.Second)
		defer ticker.Stop()
		for range ticker.C {
			client.mu.Lock()
			err := writeWAMPFrame(rw.Writer, 0x9, nil)
			if err == nil {
				err = rw.Flush()
			}
			client.mu.Unlock()
			if err != nil {
				return
			}
		}
	}()

	for {
		op, payload, err := readWAMPFrame(rw.Reader)
		if err != nil {
			return
		}
		switch op {
		case 0x8:
			client.mu.Lock()
			_ = writeWAMPFrame(rw.Writer, 0x8, nil)
			_ = rw.Flush()
			client.mu.Unlock()
			return
		case 0x9:
			client.mu.Lock()
			_ = writeWAMPFrame(rw.Writer, 0xA, payload)
			_ = rw.Flush()
			client.mu.Unlock()
		case 0x1:
			if onLog != nil {
				onLog("WAMP", string(payload), http.StatusOK, true)
			}
			var arr []any
			if json.Unmarshal(payload, &arr) == nil && len(arr) >= 2 {
				codeFloat, okCode := arr[0].(float64)
				topic, okTopic := arr[1].(string)
				if !okCode || !okTopic {
					continue
				}
				switch int(codeFloat) {
				case 5:
					client.mu.Lock()
					client.subs[topic] = true
					client.mu.Unlock()
					srv.sendInitialWAMPEvent(client, topic)
					if strings.HasPrefix(topic, "OnJsonApiEvent_chat_") && (strings.Contains(topic, "friend") || strings.Contains(topic, "presences")) {
						srv.pushSocialWAMPUpdates() // records what was sent, announces us as online
					}
				case 6:
					client.mu.Lock()
					delete(client.subs, topic)
					client.mu.Unlock()
				}
			}
		}
	}
}

func readWAMPFrame(r *bufio.Reader) (byte, []byte, error) {
	hdr := make([]byte, 2)
	if _, err := io.ReadFull(r, hdr); err != nil {
		return 0, nil, err
	}
	op := hdr[0] & 0x0F
	masked := (hdr[1] & 0x80) != 0
	length := uint64(hdr[1] & 0x7F)
	switch length {
	case 126:
		ext := make([]byte, 2)
		if _, err := io.ReadFull(r, ext); err != nil {
			return 0, nil, err
		}
		length = uint64(binary.BigEndian.Uint16(ext))
	case 127:
		ext := make([]byte, 8)
		if _, err := io.ReadFull(r, ext); err != nil {
			return 0, nil, err
		}
		length = binary.BigEndian.Uint64(ext)
	}
	if length > 8*1024*1024 {
		return 0, nil, io.ErrShortBuffer
	}
	var mask [4]byte
	if masked {
		if _, err := io.ReadFull(r, mask[:]); err != nil {
			return 0, nil, err
		}
	}
	payload := make([]byte, length)
	if _, err := io.ReadFull(r, payload); err != nil {
		return 0, nil, err
	}
	if masked {
		for i := range payload {
			payload[i] ^= mask[i%4]
		}
	}
	return op, payload, nil
}

func writeWAMPFrame(w io.Writer, op byte, payload []byte) error {
	var hdr []byte
	n := len(payload)
	if n < 126 {
		hdr = []byte{0x80 | op, byte(n)}
	} else if n < 65536 {
		hdr = []byte{0x80 | op, 126, byte(n >> 8), byte(n)}
	} else {
		hdr = make([]byte, 10)
		hdr[0] = 0x80 | op
		hdr[1] = 127
		binary.BigEndian.PutUint64(hdr[2:], uint64(n))
	}
	if _, err := w.Write(hdr); err != nil {
		return err
	}
	if n > 0 {
		_, err := w.Write(payload)
		return err
	}
	return nil
}
