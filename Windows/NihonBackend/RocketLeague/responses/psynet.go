package responses

import (
	"bufio"
	"crypto/sha1"
	"encoding/base64"
	"encoding/binary"
	"encoding/json"
	"fmt"
	"io"
	"net/http"
	"strconv"
	"strings"
	"sync"
	"time"

	"nihon/backend/RocketLeague/config"
	"nihon/backend/RocketLeague/profile"
)

type RPCDispatcher func(service string, reqBody []byte) map[string]any

func HandlePsyNetConfig(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	if r.Header.Get("If-None-Match") != "" || r.Header.Get("If-Modified-Since") != "" {
		w.WriteHeader(http.StatusNotModified)
		return
	}
	WriteJSON(w, http.StatusOK, map[string]any{
		"Services": map[string]any{
			"Auth": "http://" + s.BoundAddr() + "/rpc/Auth/AuthPlayer/v2",
		},
	})
}

func HandlePsyNetAuthPlayer(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	var req struct {
		Platform   string `json:"Platform"`
		PlayerName string `json:"PlayerName"`
		PlayerID   string `json:"PlayerID"`
		Language   string `json:"Language"`
	}
	_ = json.NewDecoder(r.Body).Decode(&req)

	s.Mu.Lock()
	if req.PlayerName != "" {
		s.Profile.DisplayName = req.PlayerName
	}
	if req.PlayerID != "" {
		s.Profile.AccountID = req.PlayerID
	}
	acc := s.UpsertAccountLocked(s.Profile.AccountID, s.Profile.DisplayName)
	s.Profile.ProductUserID = acc.ProductUserID
	s.Profile.OrganizationUserID = acc.OrganizationUserID
	s.Profile.SessionID = profile.RandomHex(16)
	s.PsySessions[s.Profile.SessionID] = acc.AccountID
	s.Profile.PsyToken = profile.MakeFakeJWT(map[string]any{
		"sub":  s.Profile.AccountID,
		"name": s.Profile.DisplayName,
		"sid":  s.Profile.SessionID,
		"iat":  time.Now().UTC().Unix(),
	})
	prof := s.Profile
	s.Mu.Unlock()

	WriteSignedPsyNetJSON(w, http.StatusOK, map[string]any{
		"Result": map[string]any{
			"IsLastChanceAuthBan": false,
			"SessionID":           prof.SessionID,
			"VerifiedPlayerName":  prof.DisplayName,
			"UseWebSocket":        true,
			"PerConURL":           "wss://ws.rlpp.psynet.gg/ws/gc?PsyConnectionType=Player",
			"PerConURLv2":         "wss://ws.rlpp.psynet.gg/ws/gc2",
			"PsyToken":            prof.PsyToken,
			"CountryRestrictions": []any{},
		},
	})
}

func HandlePsyNetGenericRPC(dispatch RPCDispatcher, w http.ResponseWriter, r *http.Request) {
	service := strings.TrimPrefix(r.URL.Path, "/rpc/")
	reqBody, _ := io.ReadAll(io.LimitReader(r.Body, 4*1024*1024))
	resp := dispatch(service, reqBody)
	WriteSignedPsyNetJSON(w, http.StatusOK, resp)
}

func HandlePsyNetWebSocket(s *profile.Store, dispatch RPCDispatcher, w http.ResponseWriter, r *http.Request) {
	key := r.Header.Get("Sec-WebSocket-Key")
	if key == "" {
		http.Error(w, "missing Sec-WebSocket-Key", http.StatusBadRequest)
		return
	}

	hj, ok := w.(http.Hijacker)
	if !ok {
		http.Error(w, "hijacking not supported", http.StatusInternalServerError)
		return
	}

	conn, rw, err := hj.Hijack()
	if err != nil {
		return
	}
	defer conn.Close()

	h := sha1.Sum([]byte(key + config.WSGUID))
	accept := base64.StdEncoding.EncodeToString(h[:])

	_, _ = rw.WriteString(
		"HTTP/1.1 101 Switching Protocols\r\n" +
			"Upgrade: websocket\r\n" +
			"Connection: Upgrade\r\n" +
			"Sec-WebSocket-Accept: " + accept + "\r\n\r\n",
	)
	if err := rw.Flush(); err != nil {
		return
	}

	s.AddWS(1)
	defer s.AddWS(-1)

	s.RecordHit("WS "+wsCatalogPath(r.URL.Path), "PsyNet", "WS", r.URL.Path, r.URL.RawQuery, http.StatusSwitchingProtocols, 0, nil, []byte("WebSocket connected"))

	var writeMu sync.Mutex
	sendFrame := func(frame []byte) error {
		writeMu.Lock()
		defer writeMu.Unlock()
		if err := writeWSFrame(rw.Writer, 0x1, frame); err != nil {
			return err
		}
		return rw.Flush()
	}

	wsAccountID := ""
	if sub := profile.ParseJWTSub(r.Header.Get("PsyToken")); sub != "" {
		wsAccountID = normalizeAccountID(sub)
	}
	wsSessionID := strings.TrimSpace(r.Header.Get("PsySessionID"))
	if wsAccountID == "" && wsSessionID != "" {
		s.Mu.RLock()
		wsAccountID = s.PsySessions[wsSessionID]
		s.Mu.RUnlock()
	}
	if wsAccountID == "" {
		if pid := strings.TrimSpace(r.Header.Get("PsyPlayerID")); pid != "" {
			wsAccountID = normalizeAccountID(pid)
		}
	}

	psyClient := &psyNetClient{
		accountID: wsAccountID,
		sessionID: wsSessionID,
		send:      sendFrame,
	}
	psyRegistered := false
	registerPsyClient := func(accID, sessID string) {
		accID = normalizeAccountID(accID)
		if accID == "" && sessID != "" {
			s.Mu.RLock()
			accID = s.PsySessions[sessID]
			s.Mu.RUnlock()
		}
		if accID == "" {
			return
		}
		if psyRegistered && psyClient.accountID == accID {
			return
		}
		if psyRegistered {
			defaultPsyNetHub.unregister(psyClient)
			psyRegistered = false
		}
		psyClient.accountID = accID
		if sessID != "" {
			psyClient.sessionID = sessID
		}
		defaultPsyNetHub.register(psyClient)
		psyRegistered = true
	}
	registerPsyClient(wsAccountID, wsSessionID)
	defer func() {
		if psyRegistered {
			defaultPsyNetHub.unregister(psyClient)
			defaultPartyManager.HandleDisconnect(psyClient.accountID)
		}
	}()

	done := make(chan struct{})
	defer close(done)

	go func() {
		ticker := time.NewTicker(30 * time.Second)
		defer ticker.Stop()
		for {
			select {
			case <-done:
				return
			case <-ticker.C:
				writeMu.Lock()
				err := writeWSFrame(rw.Writer, 0x9, nil)
				if err == nil {
					err = rw.Flush()
				}
				writeMu.Unlock()
				if err != nil {
					return
				}
			}
		}
	}()

	for {
		opcode, payload, err := readWSFrame(rw.Reader)
		if err != nil {
			return
		}

		switch opcode {
		case 0x8:
			writeMu.Lock()
			_ = writeWSFrame(rw.Writer, 0x8, nil)
			_ = rw.Flush()
			writeMu.Unlock()
			return
		case 0x9:
			writeMu.Lock()
			_ = writeWSFrame(rw.Writer, 0xA, payload)
			_ = rw.Flush()
			writeMu.Unlock()
		case 0xA:
			continue
		case 0x1, 0x2:
			svc, resp := processPsyNetMessage(s, dispatch, psyClient, registerPsyClient, payload)
			logPath := r.URL.Path
			if svc != "" {
				logPath = r.URL.Path + " [" + svc + "]"
				fmt.Printf("[RPC] %s\n", svc)
				s.AddConsoleLine(
					profile.ConsoleSegment{Text: "[RPC] " + svc},
				)
			}
			s.RecordHit("WS "+wsCatalogPath(r.URL.Path), "PsyNet", "WS", logPath, "", http.StatusOK, 0, payload, resp)
			if len(resp) > 0 {
				writeMu.Lock()
				_ = writeWSFrame(rw.Writer, opcode, resp)
				_ = rw.Flush()
				writeMu.Unlock()
			}
		}
	}
}

func wsCatalogPath(path string) string {
	if strings.HasPrefix(path, "/ws/gc2") {
		return "/ws/gc2"
	}
	return "/ws/gc"
}

func processPsyNetMessage(s *profile.Store, dispatch RPCDispatcher, client *psyNetClient, register func(accID, sessID string), payload []byte) (string, []byte) {
	text := string(payload)
	sepIdx := strings.Index(text, "\r\n\r\n")
	if sepIdx < 0 {
		return "", nil
	}

	headers := text[:sepIdx]
	reqBody := []byte(text[sepIdx+4:])
	reqID := ""
	service := ""
	sessID := ""
	playerID := ""
	tokenSub := ""
	for _, line := range strings.Split(headers, "\r\n") {
		low := strings.ToLower(line)
		if strings.HasPrefix(low, "psyrequestid:") {
			reqID = strings.TrimSpace(line[len("psyrequestid:"):])
		} else if strings.HasPrefix(low, "psyservice:") {
			service = strings.TrimSpace(line[len("psyservice:"):])
		} else if strings.HasPrefix(low, "psysessionid:") {
			sessID = strings.TrimSpace(line[len("psysessionid:"):])
		} else if strings.HasPrefix(low, "psyplayerid:") {
			playerID = strings.TrimSpace(line[len("psyplayerid:"):])
		} else if strings.HasPrefix(low, "psytoken:") {
			tokenSub = profile.ParseJWTSub(strings.TrimSpace(line[len("psytoken:"):]))
		}
	}
	if tokenSub != "" {
		register(tokenSub, sessID)
	} else if playerID != "" {
		register(playerID, sessID)
	} else if sessID != "" {
		register("", sessID)
	} else if client.accountID == "" && len(reqBody) > 2 {
		var bodyID struct {
			PlayerID        string `json:"PlayerID"`
			PrimaryPlayerID string `json:"PrimaryPlayerID"`
		}
		if json.Unmarshal(reqBody, &bodyID) == nil {
			if bodyID.PlayerID != "" {
				register(bodyID.PlayerID, sessID)
			} else if bodyID.PrimaryPlayerID != "" {
				register(bodyID.PrimaryPlayerID, sessID)
			}
		}
	}

	if reqID == "" {
		return service, nil
	}

	var resultObj map[string]any
	if strings.HasPrefix(strings.ToLower(service), "party/") {
		resultObj = HandlePartyRPC(s, client.accountID, service, reqBody)
	} else {
		resultObj = dispatch(service, reqBody)
	}
	body, err := json.Marshal(resultObj)
	if err != nil {
		body = []byte(`{"Result":{}}`)
	}
	psyTime := strconv.FormatInt(time.Now().UTC().Unix(), 10)
	sig := SignPsyNetResponse(psyTime, body)
	reply := fmt.Sprintf("PsyResponseID: %s\r\nPsyTime: %s\r\nPsySig: %s\r\n\r\n%s", reqID, psyTime, sig, string(body))
	return service, []byte(reply)
}

func readWSFrame(r *bufio.Reader) (byte, []byte, error) {
	hdr := make([]byte, 2)
	if _, err := io.ReadFull(r, hdr); err != nil {
		return 0, nil, err
	}
	opcode := hdr[0] & 0x0F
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

	var maskKey [4]byte
	if masked {
		if _, err := io.ReadFull(r, maskKey[:]); err != nil {
			return 0, nil, err
		}
	}

	payload := make([]byte, length)
	if _, err := io.ReadFull(r, payload); err != nil {
		return 0, nil, err
	}

	if masked {
		for i := range payload {
			payload[i] ^= maskKey[i%4]
		}
	}

	return opcode, payload, nil
}

func writeWSFrame(w *bufio.Writer, opcode byte, payload []byte) error {
	if err := w.WriteByte(0x80 | (opcode & 0x0F)); err != nil {
		return err
	}
	n := len(payload)
	switch {
	case n < 126:
		if err := w.WriteByte(byte(n)); err != nil {
			return err
		}
	case n <= 0xFFFF:
		if err := w.WriteByte(126); err != nil {
			return err
		}
		var ext [2]byte
		binary.BigEndian.PutUint16(ext[:], uint16(n))
		if _, err := w.Write(ext[:]); err != nil {
			return err
		}
	default:
		if err := w.WriteByte(127); err != nil {
			return err
		}
		var ext [8]byte
		binary.BigEndian.PutUint64(ext[:], uint64(n))
		if _, err := w.Write(ext[:]); err != nil {
			return err
		}
	}
	_, err := w.Write(payload)
	return err
}
