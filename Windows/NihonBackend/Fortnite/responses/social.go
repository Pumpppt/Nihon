package responses

import (
	"encoding/json"
	"fmt"
	"net/http"
	"regexp"
	"strings"

	"nihon/backend/Fortnite/profile"
)

// /party/api/v1/Fortnite/...
func HandleParty(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	p := r.URL.Path
	s.Mu.Lock()
	defer s.Mu.Unlock()

	if strings.Contains(p, "/notifications/undelivered/count") {
		WriteJSON(w, http.StatusOK, map[string]any{"invites": 0, "pings": 0})
		return
	}

	if strings.Contains(p, "/settings/privacy") {
		WriteJSON(w, http.StatusOK, map[string]any{
			"receiveInvites":        "ALL",
			"receiveIntentRequests": "ALL",
		})
		return
	}

	// GET /party/api/v1/Fortnite/user/{accountId}
	if strings.HasPrefix(p, "/party/api/v1/Fortnite/user/") {
		rest := strings.TrimPrefix(p, "/party/api/v1/Fortnite/user/")
		parts := strings.Split(rest, "/")
		aid := parts[0]

		if len(parts) >= 3 && parts[1] == "pings" {
			if r.Method == http.MethodPost {
				WriteJSON(w, http.StatusOK, map[string]any{
					"sent_by":    parts[2],
					"sent_to":    aid,
					"sent_at":    profile.NowISO(),
					"expires_at": profile.FutureISO(3600000000000),
					"meta":       map[string]any{},
				})
				return
			}
			w.WriteHeader(http.StatusNoContent)
			return
		}

		current := []any{}
		if pid, ok := s.UserParty[aid]; ok {
			if party, exists := s.Parties[pid]; exists {
				current = append(current, formatParty(party))
			}
		}
		WriteJSON(w, http.StatusOK, map[string]any{
			"current": current,
			"pending": []any{},
			"invites": []any{},
			"pings":   []any{},
		})
		return
	}

	// POST /party/api/v1/Fortnite/parties (create party)
	if p == "/party/api/v1/Fortnite/parties" && r.Method == http.MethodPost {
		var req map[string]any
		_ = json.NewDecoder(r.Body).Decode(&req)

		pid := profile.RandomHex(16)
		now := profile.NowISO()
		aid := s.ResolveAccountIDFromAuthLocked(r.Header.Get("Authorization"))
		if ji, ok := req["join_info"].(map[string]any); ok {
			if conn, ok := ji["connection"].(map[string]any); ok {
				if idStr, ok := conn["id"].(string); ok && idStr != "" {
					if idx := strings.Index(idStr, "@"); idx > 0 {
						aid = idStr[:idx]
					}
				}
			}
		}

		cfg := map[string]any{
			"type":                "DEFAULT",
			"joinability":         "OPEN",
			"discoverability":     "ALL",
			"sub_type":            "default",
			"max_size":            16,
			"invite_ttl":          14400,
			"join_confirmation":   false,
			"intention_ttl":       60,
		}
		if c, ok := req["config"].(map[string]any); ok {
			for k, v := range c {
				cfg[k] = v
			}
		}
		meta := map[string]string{}
		if m, ok := req["meta"].(map[string]any); ok {
			for k, v := range m {
				if str, ok := v.(string); ok {
					meta[k] = str
				}
			}
		}

		conns := []map[string]any{}
		if ji, ok := req["join_info"].(map[string]any); ok {
			if c, ok := ji["connection"].(map[string]any); ok {
				conns = append(conns, c)
			}
		}
		memberMeta := map[string]string{}
		if ji, ok := req["join_info"].(map[string]any); ok {
			if m, ok := ji["meta"].(map[string]any); ok {
				for k, v := range m {
					if str, ok := v.(string); ok {
						memberMeta[k] = str
					}
				}
			}
		}

		party := &profile.Party{
			ID:        pid,
			CreatedAt: now,
			UpdatedAt: now,
			Config:    cfg,
			Meta:      meta,
			Invites:   []map[string]any{},
			Revision:  0,
			Members: map[string]*profile.PartyMember{
				aid: {
					AccountID:   aid,
					Meta:        memberMeta,
					Connections: conns,
					Revision:    0,
					UpdatedAt:   now,
					JoinedAt:    now,
					Role:        "CAPTAIN",
				},
			},
		}
		s.Parties[pid] = party
		s.UserParty[aid] = pid
		WriteJSON(w, http.StatusOK, formatParty(party))
		return
	}

	// /party/api/v1/Fortnite/parties/{partyId}...
	if strings.HasPrefix(p, "/party/api/v1/Fortnite/parties/") {
		rest := strings.TrimPrefix(p, "/party/api/v1/Fortnite/parties/")
		parts := strings.Split(rest, "/")
		pid := parts[0]
		party, ok := s.Parties[pid]
		if !ok {
			if r.Method == http.MethodDelete {
				w.WriteHeader(http.StatusNoContent)
				return
			}
			WriteEpicError(w, http.StatusNotFound, "errors.com.epicgames.social.party.party_not_found", "Party not found", "party", 51002)
			return
		}

		if len(parts) == 1 {
			switch r.Method {
			case http.MethodGet:
				WriteJSON(w, http.StatusOK, formatParty(party))
			case http.MethodPatch:
				var patch map[string]any
				_ = json.NewDecoder(r.Body).Decode(&patch)
				if meta, ok := patch["meta"].(map[string]any); ok {
					if upd, ok := meta["update"].(map[string]any); ok {
						for k, v := range upd {
							if str, ok := v.(string); ok {
								party.Meta[k] = str
							}
						}
					}
					if del, ok := meta["delete"].([]any); ok {
						for _, d := range del {
							if k, ok := d.(string); ok {
								delete(party.Meta, k)
							}
						}
					}
				}
				if cfg, ok := patch["config"].(map[string]any); ok {
					for k, v := range cfg {
						party.Config[k] = v
					}
				}
				party.Revision++
				party.UpdatedAt = profile.NowISO()
				w.WriteHeader(http.StatusNoContent)
			case http.MethodDelete:
				for aid := range party.Members {
					delete(s.UserParty, aid)
				}
				delete(s.Parties, pid)
				w.WriteHeader(http.StatusNoContent)
			default:
				w.WriteHeader(http.StatusNoContent)
			}
			return
		}

		if parts[1] == "members" && len(parts) >= 3 {
			aid := parts[2]
			sub := ""
			if len(parts) >= 4 {
				sub = parts[3]
			}
			switch {
			case sub == "meta" && r.Method == http.MethodPatch:
				var patch map[string]any
				_ = json.NewDecoder(r.Body).Decode(&patch)
				if m, exists := party.Members[aid]; exists {
					if upd, ok := patch["update"].(map[string]any); ok {
						for k, v := range upd {
							if str, ok := v.(string); ok {
								m.Meta[k] = str
							}
						}
					}
					if del, ok := patch["delete"].([]any); ok {
						for _, d := range del {
							if k, ok := d.(string); ok {
								delete(m.Meta, k)
							}
						}
					}
					m.Revision++
					m.UpdatedAt = profile.NowISO()
				}
				w.WriteHeader(http.StatusNoContent)
				return
			case sub == "join" && r.Method == http.MethodPost:
				now := profile.NowISO()
				party.Members[aid] = &profile.PartyMember{
					AccountID:   aid,
					Meta:        map[string]string{},
					Connections: []map[string]any{},
					Revision:    0,
					UpdatedAt:   now,
					JoinedAt:    now,
					Role:        "MEMBER",
				}
				s.UserParty[aid] = pid
				WriteJSON(w, http.StatusOK, map[string]any{
					"status":   "JOINED",
					"party_id": pid,
				})
				return
			case r.Method == http.MethodDelete:
				delete(party.Members, aid)
				delete(s.UserParty, aid)
				if len(party.Members) == 0 {
					delete(s.Parties, pid)
				}
				w.WriteHeader(http.StatusNoContent)
				return
			default:
				w.WriteHeader(http.StatusNoContent)
				return
			}
		}

		w.WriteHeader(http.StatusNoContent)
		return
	}

	WriteJSON(w, http.StatusOK, map[string]any{})
}

func formatParty(p *profile.Party) map[string]any {
	members := make([]*profile.PartyMember, 0, len(p.Members))
	for _, m := range p.Members {
		members = append(members, m)
	}
	return map[string]any{
		"id":         p.ID,
		"created_at": p.CreatedAt,
		"updated_at": p.UpdatedAt,
		"config":     p.Config,
		"members":    members,
		"applicants": []any{},
		"meta":       p.Meta,
		"invites":    p.Invites,
		"revision":   p.Revision,
		"intentions": []any{},
	}
}

// /friends/api/...
func HandleFriends(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	p := r.URL.Path
	s.Mu.RLock()
	aid := s.ResolveAccountIDFromAuthLocked(r.Header.Get("Authorization"))
	friends := s.Friends[aid]
	if friends == nil {
		friends = []*profile.FriendEntry{}
	}
	blocked := s.Blocklist[aid]
	if blocked == nil {
		blocked = []string{}
	}
	s.Mu.RUnlock()

	switch {
	case strings.HasSuffix(p, "/summary"):
		WriteJSON(w, http.StatusOK, map[string]any{
			"friends":   friends,
			"incoming":  []any{},
			"outgoing":  []any{},
			"suggested": []any{},
			"blocklist": blocked,
			"settings": map[string]any{
				"acceptInvites": "public",
			},
			"limitsReached": map[string]any{
				"incoming": false,
				"outgoing": false,
				"accepted": false,
			},
		})
	case strings.HasSuffix(p, "/settings"):
		WriteJSON(w, http.StatusOK, map[string]any{"acceptInvites": "public"})
	case strings.Contains(p, "/blocklist"):
		WriteJSON(w, http.StatusOK, map[string]any{"blockedUsers": blocked})
	default:
		WriteJSON(w, http.StatusOK, friends)
	}
}

// /fortnite/api/statsv2/...
func HandleStatsV2(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	parts := strings.Split(strings.Trim(r.URL.Path, "/"), "/")
	aid := s.DefaultAccID
	if len(parts) > 0 {
		aid = parts[len(parts)-1]
	}
	s.Mu.RLock()
	acc := s.Accounts[aid]
	wins := 42
	if acc != nil {
		wins = acc.CrownWins
	}
	s.Mu.RUnlock()

	if strings.HasSuffix(r.URL.Path, "/query") {
		WriteJSON(w, http.StatusOK, []any{})
		return
	}
	WriteJSON(w, http.StatusOK, map[string]any{
		"startTime": 0,
		"endTime":   9223372036854775807,
		"stats": map[string]any{
			"br_placetop1_keyboardmouse_m0_playlist_defaultsolo": wins,
			"br_kills_keyboardmouse_m0_playlist_defaultsolo":     wins * 7,
			"br_matchesplayed_keyboardmouse_m0_playlist_defaultsolo": wins * 3,
		},
		"accountId": aid,
	})
}

// /api/v1/events/Fortnite/...
func HandleEvents(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	s.Mu.RLock()
	aid := s.ResolveAccountIDFromAuthLocked(r.Header.Get("Authorization"))
	s.Mu.RUnlock()
	WriteJSON(w, http.StatusOK, map[string]any{
		"player": map[string]any{
			"gameId":             "Fortnite",
			"accountId":          aid,
			"tokens":             []string{"ARENA_S28_Division1", "ARENA_S28_Division2"},
			"teams":              map[string]any{},
			"pendingPayouts":     []any{},
			"pendingPenalties":   map[string]any{},
			"persistentScores":   map[string]any{"Hype": 2500},
			"groupIdentity":      map[string]any{},
		},
		"events":    []any{},
		"templates": []any{},
		"scores":    []any{},
	})
}

// GET/POST /api/fortnite/config (Nihon dashboard / API control)
func HandleFortniteConfigAPI(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	if r.Method == http.MethodPost {
		var req struct {
			GameserverIP   string `json:"gameserverIp"`
			GameserverPort int    `json:"gameserverPort"`
			DisplayName    string `json:"displayName"`
			VBucks         *int   `json:"vbucks"`
			Level          *int   `json:"level"`
			GrantItem      string `json:"grantItem"`
		}
		if err := json.NewDecoder(r.Body).Decode(&req); err == nil {
			s.Mu.Lock()
			if req.GameserverIP != "" {
				s.GameserverIP = req.GameserverIP
			}
			if req.GameserverPort > 0 {
				s.GameserverPort = req.GameserverPort
			}
			acc := s.DefaultAccountLocked()
			if req.DisplayName != "" {
				acc.DisplayName = req.DisplayName
			}
			if req.VBucks != nil && *req.VBucks >= 0 {
				acc.VBucks = *req.VBucks
			}
			if req.Level != nil && *req.Level >= 1 {
				acc.Level = *req.Level
			}
			if req.GrantItem != "" {
				acc.EnsureItem(req.GrantItem)
				acc.AthenaRev++
			}
			s.SaveLocked()
			s.Mu.Unlock()
		}
	}

	s.Mu.RLock()
	acc := s.Accounts[s.DefaultAccID]
	resp := map[string]any{
		"gameserverIp":   s.GameserverIP,
		"gameserverPort": s.GameserverPort,
		"accountId":      acc.AccountID,
		"displayName":    acc.DisplayName,
		"vbucks":         acc.VBucks,
		"level":          acc.Level,
		"itemCount":      len(acc.Items),
		"activeSessions": len(s.Sessions),
		"activeParties":  len(s.Parties),
	}
	s.Mu.RUnlock()
	WriteJSON(w, http.StatusOK, resp)
}

var reXMLAttrID = regexp.MustCompile(`id=['"]([^'"]+)['"]`)

// WebSocket /ws/fortnite/xmpp (XMPP over WebSocket for Fortnite lobby & party)
func HandleXMPPWS(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	ws, err := upgradeWebSocket(w, r, "xmpp")
	if err != nil {
		return
	}
	defer ws.Close()

	s.Mu.RLock()
	accountID := s.DefaultAccID
	s.Mu.RUnlock()
	jid := fmt.Sprintf("%s@prod.ol.epicgames.com/V2:Fortnite:WIN::%s", accountID, profile.RandomHex(8))
	authed := false

	for {
		op, payload, err := ws.ReadMessage()
		if err != nil || op == 0x8 {
			return
		}
		if op == 0x9 {
			_ = ws.WriteFrame(0xA, payload)
			continue
		}
		msg := strings.TrimSpace(string(payload))
		switch {
		case strings.HasPrefix(msg, "<open"):
			_ = ws.WriteText(`<open xmlns="urn:ietf:params:xml:ns:xmpp-framing" from="prod.ol.epicgames.com" id="` + profile.RandomHex(8) + `" version="1.0" xml:lang="en"/>`)
			if !authed {
				_ = ws.WriteText(`<stream:features xmlns:stream="http://etherx.jabber.org/streams"><mechanisms xmlns="urn:ietf:params:xml:ns:xmpp-sasl"><mechanism>PLAIN</mechanism></mechanisms><ver xmlns="urn:xmpp:features:rosterver"/><starttls xmlns="urn:ietf:params:xml:ns:xmpp-tls"/><compression xmlns="http://jabber.org/features/compress"><method>zlib</method></compression><auth xmlns="http://jabber.org/features/iq-auth"/></stream:features>`)
			} else {
				_ = ws.WriteText(`<stream:features xmlns:stream="http://etherx.jabber.org/streams"><ver xmlns="urn:xmpp:features:rosterver"/><starttls xmlns="urn:ietf:params:xml:ns:xmpp-tls"/><bind xmlns="urn:ietf:params:xml:ns:xmpp-bind"/><compression xmlns="http://jabber.org/features/compress"><method>zlib</method></compression><session xmlns="urn:ietf:params:xml:ns:xmpp-session"/></stream:features>`)
			}

		case strings.HasPrefix(msg, "<auth"):
			authed = true
			_ = ws.WriteText(`<success xmlns="urn:ietf:params:xml:ns:xmpp-sasl"/>`)

		case strings.HasPrefix(msg, "<iq"):
			id := "1"
			if m := reXMLAttrID.FindStringSubmatch(msg); len(m) == 2 {
				id = m[1]
			}
			switch {
			case strings.Contains(msg, "urn:ietf:params:xml:ns:xmpp-bind"):
				_ = ws.WriteText(`<iq id="` + id + `" type="result" to="` + jid + `" xmlns="jabber:client"><bind xmlns="urn:ietf:params:xml:ns:xmpp-bind"><jid>` + jid + `</jid></bind></iq>`)
			case strings.Contains(msg, "jabber:iq:roster"):
				_ = ws.WriteText(`<iq id="` + id + `" type="result" to="` + jid + `" xmlns="jabber:client"><query xmlns="jabber:iq:roster"/></iq>`)
			default:
				_ = ws.WriteText(`<iq id="` + id + `" type="result" to="` + jid + `" xmlns="jabber:client"/>`)
			}

		case strings.HasPrefix(msg, "<presence"):
			_ = ws.WriteText(`<presence to="` + jid + `" from="` + jid + `" xmlns="jabber:client"><status>{"Status":"In Lobby - Nihon"}</status></presence>`)

		case strings.HasPrefix(msg, "<close"):
			_ = ws.WriteText(`<close xmlns="urn:ietf:params:xml:ns:xmpp-framing"/>`)
			return
		}
	}
}
