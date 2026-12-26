package responses

import (
	"bufio"
	"crypto/sha1"
	"encoding/base64"
	"encoding/binary"
	"errors"
	"io"
	"net"
	"net/http"
	"strings"
	"sync"

	"nihon/backend/Fortnite/config"
)

type wsConn struct {
	conn net.Conn
	rw   *bufio.ReadWriter
	wmu  sync.Mutex
}

func upgradeWebSocket(w http.ResponseWriter, r *http.Request, subprotocol string) (*wsConn, error) {
	key := r.Header.Get("Sec-WebSocket-Key")
	if key == "" {
		http.Error(w, "missing Sec-WebSocket-Key", http.StatusBadRequest)
		return nil, errors.New("missing websocket key")
	}
	hj, ok := w.(http.Hijacker)
	if !ok {
		http.Error(w, "hijacking unsupported", http.StatusInternalServerError)
		return nil, errors.New("hijacking unsupported")
	}

	h := sha1.New()
	_, _ = h.Write([]byte(key + config.WSGUID))
	accept := base64.StdEncoding.EncodeToString(h.Sum(nil))

	conn, rw, err := hj.Hijack()
	if err != nil {
		return nil, err
	}

	var sb strings.Builder
	sb.WriteString("HTTP/1.1 101 Switching Protocols\r\n")
	sb.WriteString("Upgrade: websocket\r\n")
	sb.WriteString("Connection: Upgrade\r\n")
	sb.WriteString("Sec-WebSocket-Accept: " + accept + "\r\n")
	if subprotocol != "" {
		sb.WriteString("Sec-WebSocket-Protocol: " + subprotocol + "\r\n")
	}
	sb.WriteString("\r\n")

	if _, err := rw.WriteString(sb.String()); err != nil {
		_ = conn.Close()
		return nil, err
	}
	if err := rw.Flush(); err != nil {
		_ = conn.Close()
		return nil, err
	}
	return &wsConn{conn: conn, rw: rw}, nil
}

func (c *wsConn) WriteFrame(opcode byte, payload []byte) error {
	c.wmu.Lock()
	defer c.wmu.Unlock()

	header := make([]byte, 0, 10)
	header = append(header, 0x80|opcode)
	n := len(payload)
	switch {
	case n < 126:
		header = append(header, byte(n))
	case n <= 65535:
		header = append(header, 126, byte(n>>8), byte(n))
	default:
		var buf [8]byte
		binary.BigEndian.PutUint64(buf[:], uint64(n))
		header = append(header, 127)
		header = append(header, buf[:]...)
	}
	if _, err := c.rw.Write(header); err != nil {
		return err
	}
	if n > 0 {
		if _, err := c.rw.Write(payload); err != nil {
			return err
		}
	}
	return c.rw.Flush()
}

func (c *wsConn) WriteText(msg string) error {
	return c.WriteFrame(0x1, []byte(msg))
}

func (c *wsConn) ReadMessage() (byte, []byte, error) {
	b1, err := c.rw.ReadByte()
	if err != nil {
		return 0, nil, err
	}
	b2, err := c.rw.ReadByte()
	if err != nil {
		return 0, nil, err
	}
	opcode := b1 & 0x0F
	masked := (b2 & 0x80) != 0
	length := uint64(b2 & 0x7F)
	switch length {
	case 126:
		var buf [2]byte
		if _, err := io.ReadFull(c.rw, buf[:]); err != nil {
			return 0, nil, err
		}
		length = uint64(binary.BigEndian.Uint16(buf[:]))
	case 127:
		var buf [8]byte
		if _, err := io.ReadFull(c.rw, buf[:]); err != nil {
			return 0, nil, err
		}
		length = binary.BigEndian.Uint64(buf[:])
	}
	if length > 4*1024*1024 {
		return 0, nil, errors.New("frame too large")
	}
	var maskKey [4]byte
	if masked {
		if _, err := io.ReadFull(c.rw, maskKey[:]); err != nil {
			return 0, nil, err
		}
	}
	payload := make([]byte, length)
	if length > 0 {
		if _, err := io.ReadFull(c.rw, payload); err != nil {
			return 0, nil, err
		}
	}
	if masked {
		for i := range payload {
			payload[i] ^= maskKey[i%4]
		}
	}
	return opcode, payload, nil
}

func (c *wsConn) Close() {
	_ = c.WriteFrame(0x8, nil)
	_ = c.conn.Close()
}
