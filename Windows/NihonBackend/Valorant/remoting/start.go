package remoting

import (
	"crypto/tls"
	"fmt"
	"net"
	"net/http"
	"strings"
	"time"
)

func (srv *Server) Start(port int, onLog func(method, url string, status int, found bool)) (int, error) {
	cert, _, err := makeSelfSignedLocalCert()
	if err != nil {
		return -1, err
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
	srv.port = rawLn.Addr().(*net.TCPAddr).Port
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
			status, handled := srv.traced(w, r)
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
