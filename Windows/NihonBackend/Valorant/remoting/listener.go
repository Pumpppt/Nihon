package remoting

import (
	"bufio"
	"crypto/tls"
	"net"
)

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
