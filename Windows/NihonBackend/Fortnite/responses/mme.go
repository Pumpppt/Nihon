package responses

import (
	"encoding/base64"
	"encoding/json"
	"net/http"
	"strings"
	"time"

	"nihon/backend/Fortnite/profile"
)

// GET /fortnite/api/game/v2/matchmakingservice/ticket/player/{accountId}
func HandleMatchmakingTicket(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	parts := strings.Split(strings.Trim(r.URL.Path, "/"), "/")
	accountID := s.DefaultAccID
	if len(parts) > 0 {
		accountID = parts[len(parts)-1]
	}

	q := r.URL.Query()
	bucketID := q.Get("bucketId")
	customKey := q.Get("player.option.customKey")
	playlist := "playlist_defaultsolo"
	region := "EU"
	buildID := "1"

	// bucketId format: {buildId}:{hotfix}:{region}:{playlist}
	if bucketID != "" {
		bParts := strings.Split(bucketID, ":")
		if len(bParts) >= 4 {
			buildID = bParts[0]
			region = bParts[2]
			playlist = bParts[3]
		} else if len(bParts) >= 3 {
			region = bParts[1]
			playlist = bParts[2]
		}
	}

	s.Mu.Lock()
	acc := s.GetOrCreateAccountLocked(accountID, "")
	acc.MatchmakingKey = customKey
	acc.MatchmakingReg = region
	sess := s.CreateOrGetSessionLocked(playlist, region, customKey)
	ticketID := profile.RandomHex(16)
	s.Tickets[ticketID] = &profile.MatchmakingTicket{
		TicketID:  ticketID,
		AccountID: acc.AccountID,
		Playlist:  playlist,
		Region:    region,
		CustomKey: customKey,
		BuildID:   buildID,
		SessionID: sess.ID,
		MatchID:   sess.MatchID,
		CreatedAt: time.Now().UTC(),
	}
	s.Mu.Unlock()
	addr := s.BoundAddr()

	payloadObj := map[string]any{
		"playerId":  acc.AccountID,
		"partyPlayerIds": []string{acc.AccountID},
		"bucketId":  bucketID,
		"attributes": map[string]any{
			"player.userAgent":         r.Header.Get("User-Agent"),
			"player.preferredSubregion": region,
			"player.option.spectator":  "false",
			"player.inputTypes":        "",
			"playlist.revision":        "1",
			"player.teamFormat":        "fun",
		},
		"expireAt":  profile.FutureISO(15 * time.Minute),
		"nonce":     ticketID,
		"sessionId": sess.ID,
		"matchId":   sess.MatchID,
	}
	rawPayload, _ := json.Marshal(payloadObj)
	encodedPayload := base64.StdEncoding.EncodeToString(rawPayload)

	WriteJSON(w, http.StatusOK, map[string]any{
		"serviceUrl": "ws://" + addr + "/ws/fortnite/matchmaker",
		"ticketType": "mms-player",
		"payload":    encodedPayload,
		"signature":  profile.RandomHex(32),
	})
}

// GET /fortnite/api/game/v2/matchmaking/account/{accountId}/session/{sessionId}
func HandleMatchmakingAccountSession(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	parts := strings.Split(strings.Trim(r.URL.Path, "/"), "/")
	// fortnite / api / game / v2 / matchmaking / account / {accountId} / session / {sessionId}
	accountID := s.DefaultAccID
	sessionID := ""
	for i := 0; i < len(parts); i++ {
		if parts[i] == "account" && i+1 < len(parts) {
			accountID = parts[i+1]
		}
		if parts[i] == "session" && i+1 < len(parts) {
			sessionID = parts[i+1]
		}
	}
	WriteJSON(w, http.StatusOK, map[string]any{
		"accountId": accountID,
		"sessionId": sessionID,
		"key":       "none",
	})
}

// /fortnite/api/matchmaking/session...
func HandleMatchmakingSession(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	p := r.URL.Path

	if p == "/fortnite/api/matchmaking/session" && r.Method == http.MethodPost {
		var req map[string]any
		_ = json.NewDecoder(r.Body).Decode(&req)
		s.Mu.Lock()
		sess := s.CreateOrGetSessionLocked("playlist_defaultsolo", "EU", "")
		if ip, ok := req["serverAddress"].(string); ok && ip != "" {
			sess.ServerAddress = ip
		}
		if port, ok := req["serverPort"].(float64); ok && port > 0 {
			sess.ServerPort = int(port)
		}
		if name, ok := req["serverName"].(string); ok && name != "" {
			sess.ServerName = name
		}
		if attrs, ok := req["attributes"].(map[string]any); ok {
			for k, v := range attrs {
				sess.Attributes[k] = v
			}
		}
		resp := profile.FormatSessionJSON(sess)
		s.Mu.Unlock()
		WriteJSON(w, http.StatusOK, resp)
		return
	}

	if strings.HasPrefix(p, "/fortnite/api/matchmaking/session/findPlayer/") {
		WriteJSON(w, http.StatusOK, []any{})
		return
	}

	if p == "/fortnite/api/matchmaking/session/matchMakingRequest" {
		s.Mu.Lock()
		if len(s.Sessions) == 0 {
			s.CreateOrGetSessionLocked("playlist_defaultsolo", "EU", "")
		}
		out := make([]map[string]any, 0, len(s.Sessions))
		for _, sess := range s.Sessions {
			out = append(out, profile.FormatSessionJSON(sess))
		}
		s.Mu.Unlock()
		WriteJSON(w, http.StatusOK, out)
		return
	}

	rest := strings.TrimPrefix(p, "/fortnite/api/matchmaking/session/")
	parts := strings.Split(rest, "/")
	sessionID := parts[0]

	if len(parts) > 1 {
		sub := parts[1]
		switch sub {
		case "join", "heartbeat", "stop", "start":
			w.WriteHeader(http.StatusNoContent)
			return
		case "players":
			s.Mu.Lock()
			sess, ok := s.Sessions[sessionID]
			if !ok {
				sess = s.CreateOrGetSessionLocked("playlist_defaultsolo", "EU", "")
				sess.ID = sessionID
				s.Sessions[sessionID] = sess
			}
			resp := profile.FormatSessionJSON(sess)
			s.Mu.Unlock()
			WriteJSON(w, http.StatusOK, resp)
			return
		}
	}

	s.Mu.Lock()
	sess, ok := s.Sessions[sessionID]
	if !ok {
		sess = s.CreateOrGetSessionLocked("playlist_defaultsolo", "EU", "")
		if sessionID != "" {
			sess.ID = sessionID
			s.Sessions[sessionID] = sess
		}
	}
	if r.Method == http.MethodPut {
		var upd map[string]any
		if err := json.NewDecoder(r.Body).Decode(&upd); err == nil {
			if attrs, ok := upd["attributes"].(map[string]any); ok {
				for k, v := range attrs {
					sess.Attributes[k] = v
				}
			}
		}
	}
	resp := profile.FormatSessionJSON(sess)
	s.Mu.Unlock()

	if r.Method == http.MethodDelete {
		s.Mu.Lock()
		delete(s.Sessions, sessionID)
		s.Mu.Unlock()
		w.WriteHeader(http.StatusNoContent)
		return
	}

	WriteJSON(w, http.StatusOK, resp)
}

// WebSocket /ws/fortnite/matchmaker (MME Matchmaking WebSocket)
func HandleMatchmakerWS(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	ws, err := upgradeWebSocket(w, r, "")
	if err != nil {
		return
	}
	defer ws.Close()

	ticketID := profile.RandomHex(16)
	sessionID := ""
	matchID := ""

	// Try to parse ticket from Authorization: Epic-Signed mms-player <payload> <sig>
	auth := r.Header.Get("Authorization")
	fields := strings.Fields(auth)
	for _, f := range fields {
		if raw, err := base64.StdEncoding.DecodeString(f); err == nil {
			var p map[string]any
			if json.Unmarshal(raw, &p) == nil {
				if n, ok := p["nonce"].(string); ok && n != "" {
					ticketID = n
				}
				if sid, ok := p["sessionId"].(string); ok && sid != "" {
					sessionID = sid
				}
				if mid, ok := p["matchId"].(string); ok && mid != "" {
					matchID = mid
				}
			}
		}
	}

	s.Mu.Lock()
	if sessionID == "" {
		sess := s.CreateOrGetSessionLocked("playlist_defaultsolo", "EU", "")
		sessionID = sess.ID
		matchID = sess.MatchID
	}
	if matchID == "" {
		matchID = profile.RandomHex(16)
	}
	s.Mu.Unlock()

	sendJSON := func(v any) bool {
		b, err := json.Marshal(v)
		if err != nil {
			return false
		}
		return ws.WriteText(string(b)) == nil
	}

	// Drain client frames (pings/close) in background
	done := make(chan struct{})
	go func() {
		defer close(done)
		for {
			op, data, err := ws.ReadMessage()
			if err != nil {
				return
			}
			if op == 0x8 {
				return
			}
			if op == 0x9 {
				_ = ws.WriteFrame(0xA, data)
			}
		}
	}()

	steps := []struct {
		delay time.Duration
		msg   map[string]any
	}{
		{
			delay: 150 * time.Millisecond,
			msg: map[string]any{
				"payload": map[string]any{"state": "Connecting"},
				"name":    "StatusUpdate",
			},
		},
		{
			delay: 350 * time.Millisecond,
			msg: map[string]any{
				"payload": map[string]any{
					"totalPlayers":     1,
					"connectedPlayers": 1,
					"state":            "Waiting",
				},
				"name": "StatusUpdate",
			},
		},
		{
			delay: 500 * time.Millisecond,
			msg: map[string]any{
				"payload": map[string]any{
					"ticketId":         ticketID,
					"queuedPlayers":    0,
					"estimatedWaitSec": 0,
					"status":           map[string]any{},
					"state":            "Queued",
				},
				"name": "StatusUpdate",
			},
		},
		{
			delay: 500 * time.Millisecond,
			msg: map[string]any{
				"payload": map[string]any{
					"matchId": matchID,
					"state":   "SessionAssignment",
				},
				"name": "StatusUpdate",
			},
		},
		{
			delay: 400 * time.Millisecond,
			msg: map[string]any{
				"payload": map[string]any{
					"matchId":      matchID,
					"sessionId":    sessionID,
					"joinDelaySec": 1,
				},
				"name": "Play",
			},
		},
	}

	for _, st := range steps {
		select {
		case <-done:
			return
		case <-time.After(st.delay):
			if !sendJSON(st.msg) {
				return
			}
		}
	}

	// Keep socket briefly alive until client disconnects to join gameserver
	select {
	case <-done:
	case <-time.After(30 * time.Second):
	}
}
