package remoting

import (
	"crypto/tls"
	"encoding/base64"
	"encoding/json"
	"fmt"
	"net"
	"net/http"
	"os"
	"strings"
	"time"

	"nihon/backend/Valorant/responses"
	"nihon/backend/Valorant/state"
)

func (srv *Server) handleChatAndSocialHTTP(w http.ResponseWriter, r *http.Request, p string) (int, bool, bool) {
	s := srv.State
	id := srv.identify(r.RemoteAddr)
	puuid, gn, tl, partyID, ver, lvl := id.puuid, id.gn, id.tl, id.partyID, id.ver, id.lvl
	accessTok, entTok := id.tokens()

	switch {
	case p == "/chat/v1/session":
		responses.Write(w, http.StatusOK, "chat_session.json", map[string]string{
			"PUUID": puuid, "GAME_NAME": gn, "TAG_LINE": tl,
		})
		return http.StatusOK, true, true

	case p == "/chat/v1/session/state", p == "/chat/v2/session/state":
		responses.Write(w, http.StatusOK, "chat_session_state.json", nil)
		return http.StatusOK, true, true

	case p == "/chat/v1/session/platform", p == "/chat/v2/session/platform":
		responses.Write(w, http.StatusOK, "chat_session_platform.json", nil)
		return http.StatusOK, true, true

	case p == "/chat/v1/config":
		responses.Write(w, http.StatusOK, "chat_config.json", nil)
		return http.StatusOK, true, true

	case p == "/chat/v1/errors":
		responses.Write(w, http.StatusOK, "chat_errors.json", nil)
		return http.StatusOK, true, true

	case p == "/chat/v2/me", p == "/chat/v3/me":
		if r.Method == http.MethodDelete {
			srv.chatMu.Lock()
			delete(srv.meState, puuid)
			srv.chatMu.Unlock()
			w.WriteHeader(http.StatusNoContent)
			return http.StatusNoContent, true, true
		}
		if r.Method == http.MethodPut || r.Method == http.MethodPost {
			var body map[string]any
			if json.NewDecoder(r.Body).Decode(&body) == nil && body != nil {
				srv.chatMu.Lock()
				if srv.meState[puuid] == nil {
					srv.meState[puuid] = map[string]any{}
				}
				for k, v := range body {
					srv.meState[puuid][k] = v
				}
				avail, _ := srv.meState[puuid]["availability"].(string)
				srv.chatMu.Unlock()
				if avail != "" {
					sharedSocialStore.SetOfflineOverride(puuid, gn, tl, strings.EqualFold(avail, "offline"))
				}
			}
			me := srv.buildMePayload(puuid, gn, tl)
			srv.emitTo(puuid, "OnJsonApiEvent_chat_v2_me", "/chat/v2/me", me)
			srv.emitTo(puuid, "OnJsonApiEvent_chat_v3_me", "/chat/v3/me", me)
			srv.pushSocialWAMPUpdates()
			state.WriteJSON(w, http.StatusOK, me)
			return http.StatusOK, true, true
		}
		state.WriteJSON(w, http.StatusOK, srv.buildMePayload(puuid, gn, tl))
		return http.StatusOK, true, true

	case p == "/chat/v1/friends", p == "/chat/v2/friends", p == "/chat/v3/friends", p == "/chat/v4/friends", p == "/chat/v5/friends",
		p == "/friends/v1/friends":
		if r.Method == http.MethodDelete {
			var body map[string]any
			_ = json.NewDecoder(r.Body).Decode(&body)
			target, _ := body["pid"].(string)
			if target == "" {
				target, _ = body["puuid"].(string)
			}
			srv.removeFriend(puuid, gn, tl, target)
		}
		state.WriteJSON(w, http.StatusOK, srv.buildFriendsPayload(puuid, gn, tl))
		return http.StatusOK, true, true

	case strings.HasPrefix(p, "/chat/v4/friends/"), strings.HasPrefix(p, "/chat/v3/friends/"):
		if r.Method == http.MethodDelete {
			target := strings.TrimPrefix(p, "/chat/v4/friends/")
			if target == p {
				target = strings.TrimPrefix(p, "/chat/v3/friends/")
			}
			target = strings.Trim(target, "/")
			srv.removeFriend(puuid, gn, tl, target)
			w.WriteHeader(http.StatusNoContent)
			return http.StatusNoContent, true, true
		}
		state.WriteJSON(w, http.StatusOK, map[string]any{})
		return http.StatusOK, true, true

	case p == "/chat/v4/presences", p == "/chat/v3/presences":
		state.WriteJSON(w, http.StatusOK, srv.buildPresencesPayload(puuid, gn, tl, partyID, ver, lvl))
		return http.StatusOK, true, true

	case p == "/chat/v1/blocked", p == "/chat/v2/blocked", p == "/chat/v3/blocked", p == "/chat/v4/blocked", p == "/chat/v5/blocked",
		p == "/friends/v1/blocked":
		responses.Write(w, http.StatusOK, "chat_blocked.json", nil)
		return http.StatusOK, true, true

	case p == "/chat/v1/friendrequests", p == "/chat/v2/friendrequests", p == "/chat/v3/friendrequests", p == "/chat/v4/friendrequests", p == "/chat/v5/friendrequests",
		p == "/friends/v1/requests":
		if r.Method == http.MethodPost || r.Method == http.MethodPut {
			srv.handleFriendRequestPost(r, puuid, gn, tl)
			state.WriteJSON(w, http.StatusOK, srv.buildFriendRequestsPayload(puuid, gn, tl))
			return http.StatusOK, true, true
		}
		if r.Method == http.MethodDelete {
			target := r.URL.Query().Get("puuid")
			if target == "" {
				target = r.URL.Query().Get("id")
			}
			if target == "" {
				var body map[string]any
				if json.NewDecoder(r.Body).Decode(&body) == nil && body != nil {
					target, _ = body["puuid"].(string)
					if target == "" {
						target, _ = body["pid"].(string)
					}
					if target == "" {
						target, _ = body["id"].(string)
					}
				}
			}
			if target != "" {
				sharedSocialStore.RemoveRequestOrFriend(puuid, gn, tl, target, false)
				srv.pushSocialWAMPUpdates()
			}
			w.WriteHeader(http.StatusNoContent)
			return http.StatusNoContent, true, true
		}
		state.WriteJSON(w, http.StatusOK, srv.buildFriendRequestsPayload(puuid, gn, tl))
		return http.StatusOK, true, true

	case strings.HasPrefix(p, "/chat/v6/conversations"), strings.HasPrefix(p, "/chat/v4/conversations"), strings.HasPrefix(p, "/chat/v3/conversations"):
		if strings.HasSuffix(p, "/messages") {
			cid := srv.extractConversationID(p, partyID)
			if r.Method == http.MethodPost {
				msg := srv.handlePostChatMessage(r, puuid, cid)
				state.WriteJSON(w, http.StatusOK, map[string]any{"messages": []map[string]any{msg}})
				return http.StatusOK, true, true
			}
			state.WriteJSON(w, http.StatusOK, map[string]any{"messages": srv.getChatMessages(puuid, cid)})
			return http.StatusOK, true, true
		}

		if r.Method == http.MethodDelete {
			queryType := r.URL.Query().Get("type")
			queryCid := r.URL.Query().Get("cid")
			if queryCid == "" || queryType == "" {
				var body map[string]any
				if json.NewDecoder(r.Body).Decode(&body) == nil && body != nil {
					if queryCid == "" {
						queryCid, _ = body["cid"].(string)
					}
					if queryType == "" {
						queryType, _ = body["type"].(string)
					}
				}
			}
			srv.handleDeleteConversations(puuid, p, queryType, queryCid)
			w.WriteHeader(http.StatusNoContent)
			return http.StatusNoContent, true, true
		}

		if r.Method == http.MethodPost {
			conv := srv.handleCreateConversation(r, puuid, partyID)
			state.WriteJSON(w, http.StatusOK, conv)
			return http.StatusOK, true, true
		}

		if strings.Contains(p, "ares-pregame") {
			state.WriteJSON(w, http.StatusOK, map[string]any{"conversations": srv.listConversations(puuid, "ares-pregame")})
			return http.StatusOK, true, true
		}
		if strings.Contains(p, "ares-coregame") {
			state.WriteJSON(w, http.StatusOK, map[string]any{"conversations": srv.listConversations(puuid, "ares-coregame")})
			return http.StatusOK, true, true
		}
		if strings.Contains(p, "ares-parties") {
			state.WriteJSON(w, http.StatusOK, map[string]any{"conversations": srv.listConversations(puuid, "ares-parties")})
			return http.StatusOK, true, true
		}

		state.WriteJSON(w, http.StatusOK, map[string]any{"conversations": srv.listConversations(puuid, "")})
		return http.StatusOK, true, true

	case strings.HasPrefix(p, "/chat/v5/participants"):
		state.WriteJSON(w, http.StatusOK, map[string]any{"participants": srv.listParticipants(puuid, r.URL.Query().Get("cid"))})
		return http.StatusOK, true, true

	case strings.HasPrefix(p, "/chat/v6/messages"), strings.HasPrefix(p, "/chat/v5/messages"):
		if r.Method == http.MethodPost {
			msg := srv.handlePostChatMessage(r, puuid, "")
			state.WriteJSON(w, http.StatusOK, map[string]any{"messages": []map[string]any{msg}})
			return http.StatusOK, true, true
		}
		cid := r.URL.Query().Get("cid")
		state.WriteJSON(w, http.StatusOK, map[string]any{"messages": srv.getChatMessages(puuid, cid)})
		return http.StatusOK, true, true

	case p == "/chat/v1/settings", p == "/chat/v1/device-settings":
		responses.Write(w, http.StatusOK, "chat_settings.json", nil)
		return http.StatusOK, true, true

	case strings.HasPrefix(p, "/player-preferences/v1/ready"):
		state.WriteJSON(w, http.StatusOK, true)
		return http.StatusOK, true, true

	case strings.HasPrefix(p, "/player-preferences/v1/data-json/"):
		prefKey := strings.TrimPrefix(p, "/player-preferences/v1/data-json/")
		if prefKey == "" {
			prefKey = "RoamingSet"
		}
		if r.Method == http.MethodPut || r.Method == http.MethodPost {
			var body map[string]any
			if json.NewDecoder(r.Body).Decode(&body) == nil && body != nil {
				wrapped := body
				if _, hasLower := body["data"]; !hasLower {
					if d, hasUpper := body["Data"]; hasUpper {
						wrapped = map[string]any{"data": d, "modified": time.Now().UTC().UnixMilli(), "type": prefKey}
					} else {
						wrapped = map[string]any{"data": body, "modified": time.Now().UTC().UnixMilli(), "type": prefKey}
					}
				} else {
					if _, ok := wrapped["modified"]; !ok {
						wrapped["modified"] = time.Now().UTC().UnixMilli()
					}
					if _, ok := wrapped["type"]; !ok {
						wrapped["type"] = prefKey
					}
				}
				s.Mu.Lock()
				s.Preferences[prefKey] = wrapped
				s.Mu.Unlock()
				s.Save()
				state.WriteJSON(w, http.StatusOK, wrapped)
				return http.StatusOK, true, true
			}
			state.WriteJSON(w, http.StatusOK, map[string]any{"data": map[string]any{}, "modified": time.Now().UTC().UnixMilli(), "type": prefKey})
			return http.StatusOK, true, true
		}
		s.Mu.RLock()
		saved, exists := s.Preferences[prefKey]
		s.Mu.RUnlock()
		if exists && saved != nil {
			state.WriteJSON(w, http.StatusOK, saved)
			return http.StatusOK, true, true
		}
		state.WriteJSON(w, http.StatusOK, map[string]any{
			"data": map[string]any{
				"roamingSetttingsVersion": 7,
				"floatSettings":           []any{}, "intSettings": []any{}, "boolSettings": []any{},
				"stringSettings": []any{}, "actionMappings": []any{}, "axisMappings": []any{}, "settingsProfiles": []any{},
			},
			"modified": time.Now().UTC().UnixMilli(),
			"type":     prefKey,
		})
		return http.StatusOK, true, true

	case p == "/riot-messaging-service/v1/out-of-sync", strings.HasPrefix(p, "/riot-messaging-service/v1/message/"):
		w.WriteHeader(http.StatusNotFound)
		return http.StatusNotFound, true, true

	case p == "/riot-messaging-service/v1/state":
		responses.Write(w, http.StatusOK, "rms_state.json", nil)
		return http.StatusOK, true, true

	case p == "/riot-messaging-service/v1/session":
		state.WriteJSON(w, http.StatusOK, map[string]any{"state": "CONNECTED", "token": accessTok, "subject": puuid})
		return http.StatusOK, true, true

	case p == "/riot-messaging-service/v1/entitlements":
		state.WriteJSON(w, http.StatusOK, map[string]any{"token": entTok})
		return http.StatusOK, true, true

	case strings.HasPrefix(p, "/anti-addiction/"):
		state.WriteJSON(w, http.StatusNotFound, map[string]any{
			"errorCode":  "NO_POLICY",
			"httpStatus": http.StatusNotFound,
			"message":    "No active anti-addiction policy",
		})
		return http.StatusNotFound, true, true

	case p == "/process-control/v1/process":
		state.WriteJSON(w, http.StatusOK, map[string]any{"status": "Running"})
		return http.StatusOK, true, true

	case strings.HasPrefix(p, "/process-control/"), strings.HasPrefix(p, "/telemetry/"), strings.HasPrefix(p, "/age-restriction/"), strings.HasPrefix(p, "/app-command/"):
		state.WriteJSON(w, http.StatusOK, map[string]any{"status": "ok"})
		return http.StatusOK, true, true

	case strings.HasPrefix(p, "/riot-status/"):
		state.WriteJSON(w, http.StatusOK, map[string]any{"maintenances": []any{}, "incidents": []any{}})
		return http.StatusOK, true, true

	case strings.HasPrefix(p, "/voice-chat/"):
		if strings.Contains(p, "/sessions") || strings.Contains(p, "/devices") {
			state.WriteJSON(w, http.StatusOK, []any{})
			return http.StatusOK, true, true
		}
		state.WriteJSON(w, http.StatusOK, map[string]any{})
		return http.StatusOK, true, true

	case p == "/help", p == "/swagger/v3/openapi.json":
		state.WriteJSON(w, http.StatusOK, map[string]any{"events": map[string]any{}, "functions": map[string]any{}, "types": map[string]any{}})
		return http.StatusOK, true, true
	}
	return 0, false, false
}

func (srv *Server) chatSessionPayload(puuid, gn, tl string) map[string]any {
	return map[string]any{
		"connected": true, "federated": true, "game_name": gn, "game_tag": tl,
		"isLoaded": true, "loaded": true, "name": gn,
		"pid": puuid + "@eu1.pvp.net", "puuid": puuid,
		"region": "eu1", "resource": "RC-NIHON",
		"sessionState": "connected", "state": "connected",
	}
}

func (srv *Server) buildMePayload(puuid, gn, tl string) map[string]any {
	srv.chatMu.Lock()
	avail, _ := srv.meState[puuid]["availability"].(string)
	st, _ := srv.meState[puuid]["state"].(string)
	priv := srv.meState[puuid]["private"]
	statusMsg, _ := srv.meState[puuid]["statusMessage"].(string)
	if statusMsg == "" {
		statusMsg, _ = srv.meState[puuid]["msg"].(string)
	}
	shared := srv.meState[puuid]["shared"]
	srv.chatMu.Unlock()

	if avail == "" {
		avail = "chat"
	}
	if st == "" {
		st = "chat"
	}

	out := map[string]any{
		"availability": avail, "game_name": gn, "game_tag": tl, "msg": statusMsg, "name": gn,
		"pid": puuid + "@eu1.pvp.net", "product": "valorant", "puuid": puuid,
		"region": "eu1", "state": st,
	}
	if priv != nil {
		out["private"] = priv
	}
	if statusMsg != "" {
		out["statusMessage"] = statusMsg
	}
	if shared != nil {
		out["shared"] = shared
	}
	return out
}

func (srv *Server) buildLocalPresence(puuid, gn, tl, partyID, ver string, lvl int) map[string]any {
	srv.chatMu.Lock()
	avail, _ := srv.meState[puuid]["availability"].(string)
	st, _ := srv.meState[puuid]["state"].(string)
	privRaw, hasPriv := srv.meState[puuid]["private"].(string)
	statusMsg, _ := srv.meState[puuid]["statusMessage"].(string)
	if statusMsg == "" {
		statusMsg, _ = srv.meState[puuid]["msg"].(string)
	}
	srv.chatMu.Unlock()

	if st == "" {
		if avail != "" {
			st = avail
		} else {
			st = "chat"
		}
	}

	if !hasPriv || privRaw == "" {
		privJSON, _ := json.Marshal(map[string]any{
			"isValid":                    true,
			"sessionLoopState":           "MENUS",
			"partyOwnerSessionLoopState": "MENUS",
			"partyId":                    partyID,
			"partySize":                  1,
			"maxPartySize":               5,
			"partyAccessibility":         "CLOSED",
			"queueId":                    "unrated",
			"partyClientVersion":         ver,
			"playerCardId":               "9fb348bc-41a0-91ad-8a3e-818035c4e561",
			"playerTitleId":              "d13e579c-435e-44d4-cec2-6eae5a3c5ed4",
			"accountLevel":               lvl,
			"competitiveTier":            27,
			"leaderboardPosition":        0,
			"isIdle":                     false,
		})
		privRaw = base64.StdEncoding.EncodeToString(privJSON)
	}

	return map[string]any{
		"actor": nil, "basic": "", "details": nil,
		"game_name": gn, "game_tag": tl, "location": nil, "msg": statusMsg,
		"name": gn, "patchline": "live", "pid": puuid + "@eu1.pvp.net",
		"platform": "riot", "private": privRaw,
		"privateJwt": nil, "product": "valorant", "puuid": puuid,
		"region": "eu1", "resource": "RC-NIHON", "state": st,
		"summary": "", "time": time.Now().UTC().UnixMilli(),
	}
}

func chatDomainFromCID(cid string) string {
	switch {
	case strings.Contains(cid, "@ares-parties"):
		return "ares-parties"
	case strings.Contains(cid, "@ares-pregame"):
		return "ares-pregame"
	case strings.Contains(cid, "@ares-coregame"):
		return "ares-coregame"
	default:
		return ""
	}
}

func chatScopedURI(base, cid string) string {
	if domain := chatDomainFromCID(cid); domain != "" {
		return base + "/" + domain
	}
	return base
}

func (srv *Server) extractConversationID(path, partyID string) string {
	rest := path
	for _, prefix := range []string{"/chat/v6/conversations/", "/chat/v4/conversations/", "/chat/v3/conversations/"} {
		if strings.HasPrefix(rest, prefix) {
			rest = strings.TrimPrefix(rest, prefix)
			break
		}
	}
	rest = strings.TrimSuffix(rest, "/messages")
	rest = strings.Trim(rest, "/")
	if rest != "" && rest != "ares-parties" {
		return rest
	}
	return partyID + "@ares-parties.eu1.pvp.net"
}

func (srv *Server) sendInitialWAMPEvent(client *wampClient, topic string) {
	id := srv.profile(client.puuid)
	puuid, gn, tl, partyID, ver, lvl := id.puuid, id.gn, id.tl, id.partyID, id.ver, id.lvl
	accessTok, _ := id.tokens()

	var uri string
	var data any
	switch topic {
	case "OnJsonApiEvent_chat_v1_session":
		uri = "/chat/v1/session"
		data = srv.chatSessionPayload(puuid, gn, tl)
	case "OnJsonApiEvent_chat_v2_me":
		uri = "/chat/v2/me"
		data = srv.buildMePayload(puuid, gn, tl)
	case "OnJsonApiEvent_chat_v4_presences":
		uri = "/chat/v4/presences"
		data = srv.buildPresencesPayload(puuid, gn, tl, partyID, ver, lvl)
	case "OnJsonApiEvent_chat_v3_friends":
		uri = "/chat/v3/friends"
		data = srv.buildFriendsPayload(puuid, gn, tl)
	case "OnJsonApiEvent_chat_v4_friends":
		uri = "/chat/v4/friends"
		data = srv.buildFriendsPayload(puuid, gn, tl)
	case "OnJsonApiEvent_chat_v4_friendrequests":
		uri = "/chat/v4/friendrequests"
		data = srv.buildFriendRequestsPayload(puuid, gn, tl)
	case "OnJsonApiEvent_chat_v4_blocked":
		uri = "/chat/v4/blocked"
		data = map[string]any{"blocked": []any{}}
	case "OnJsonApiEvent_chat_v6_conversations":
		convs := srv.listConversations(puuid, "")
		if len(convs) == 0 {
			_ = client.sendJSON([]any{8, topic, map[string]any{
				"data":      map[string]any{"conversations": []any{}},
				"eventType": "Update",
				"uri":       "/chat/v6/conversations",
			}})
			return
		}
		for _, conv := range convs {
			cid, _ := conv["cid"].(string)
			_ = client.sendJSON([]any{8, topic, map[string]any{
				"data":      map[string]any{"conversations": []map[string]any{conv}},
				"eventType": "Create",
				"uri":       chatScopedURI("/chat/v6/conversations", cid),
			}})
		}
		return
	case "OnJsonApiEvent_chat_v5_participants":
		parts := srv.listParticipants(puuid, "")
		if len(parts) == 0 {
			_ = client.sendJSON([]any{8, topic, map[string]any{
				"data":      map[string]any{"participants": []any{}},
				"eventType": "Update",
				"uri":       "/chat/v5/participants",
			}})
			return
		}
		for _, part := range parts {
			cid, _ := part["cid"].(string)
			_ = client.sendJSON([]any{8, topic, map[string]any{
				"data":      map[string]any{"participants": []map[string]any{part}},
				"eventType": "Update",
				"uri":       chatScopedURI("/chat/v5/participants", cid),
			}})
		}
		return
	case "OnJsonApiEvent_chat_v1_settings":
		uri = "/chat/v1/settings"
		data = map[string]any{
			"bounce-offline-messages": false,
			"chat-group-collapsed":    map[string]any{},
			"chat-status-message":     "",
			"chat-visibility":         "online",
		}
	case "OnJsonApiEvent_riot-messaging-service_v1_session":
		uri = "/riot-messaging-service/v1/session"
		data = map[string]any{"state": "CONNECTED", "token": accessTok, "subject": puuid}
	default:
		return
	}
	_ = client.sendJSON([]any{8, topic, map[string]any{"data": data, "eventType": "Update", "uri": uri}})
}

func (srv *Server) startXMPPServer(tlsCfg *tls.Config) {
	ln, err := tls.Listen("tcp", "127.0.0.1:5223", tlsCfg)
	if err != nil {
		return
	}
	fmt.Println("[VALORANT] Local XMPP chat stub on 127.0.0.1:5223")
	go func() {
		for {
			conn, err := ln.Accept()
			if err != nil {
				return
			}
			go srv.handleXMPPConn(conn)
		}
	}()
}

func (srv *Server) handleXMPPConn(conn net.Conn) {
	defer conn.Close()
	s := srv.State
	s.Mu.RLock()
	puuid, gn, tl := s.PUUID, s.GameName, s.TagLine
	s.Mu.RUnlock()

	jid := puuid + "@eu1.pvp.net/RC-NIHON"
	authenticated := false
	trace := os.Getenv("NIHON_CHAT_TRACE") == "1"
	if trace {
		fmt.Printf("[XMPP] connected %s\n", conn.RemoteAddr())
		defer fmt.Printf("[XMPP] disconnected %s\n", conn.RemoteAddr())
	}

	buf := make([]byte, 4096)
	var pending string
	for {
		n, err := conn.Read(buf)
		if err != nil || n == 0 {
			return
		}
		pending += string(buf[:n])
		if trace {
			fmt.Printf("[XMPP] << %s\n", pending)
		}

		for {
			idx := strings.Index(pending, "<stream:stream")
			if idx == -1 {
				break
			}
			end := strings.IndexByte(pending[idx:], '>')
			if end == -1 {
				break
			}
			pending = pending[:idx] + pending[idx+end+1:]
			var resp string
			if !authenticated {
				resp = `<?xml version='1.0'?><stream:stream from='eu1.pvp.net' id='nihon-xmpp-1' version='1.0' xmlns='jabber:client' xmlns:stream='http://etherx.jabber.org/streams'><stream:features><mechanisms xmlns='urn:ietf:params:xml:ns:xmpp-sasl'><mechanism>X-Riot-RSO-PAS</mechanism><mechanism>PLAIN</mechanism></mechanisms></stream:features>`
			} else {
				resp = `<?xml version='1.0'?><stream:stream from='eu1.pvp.net' id='nihon-xmpp-2' version='1.0' xmlns='jabber:client' xmlns:stream='http://etherx.jabber.org/streams'><stream:features><bind xmlns='urn:ietf:params:xml:ns:xmpp-bind'/><session xmlns='urn:ietf:params:xml:ns:xmpp-session'/></stream:features>`
			}
			_, _ = conn.Write([]byte(resp))
		}

		pending = strings.TrimLeft(pending, " \t\r\n")
		if strings.HasPrefix(pending, "<?xml") {
			if end := strings.Index(pending, "?>"); end != -1 {
				pending = pending[end+2:]
			}
		}

		for {
			stanza, rest, ok := extractXMPPStanza(pending, "auth")
			if !ok {
				break
			}
			pending = rest
			_ = stanza
			authenticated = true
			_, _ = conn.Write([]byte(`<success xmlns='urn:ietf:params:xml:ns:xmpp-sasl'/>`))
		}

		for {
			stanza, rest, ok := extractXMPPStanza(pending, "iq")
			if !ok {
				break
			}
			pending = rest
			id := xmppAttr(stanza, "id")
			if id == "" {
				id = "1"
			}
			iqType := xmppAttr(stanza, "type")
			switch {
			case strings.Contains(stanza, "<bind"):
				_, _ = conn.Write([]byte(`<iq type='result' id='` + id + `'><bind xmlns='urn:ietf:params:xml:ns:xmpp-bind'><jid>` + jid + `</jid></bind></iq>`))
			case strings.Contains(stanza, "<session"):
				_, _ = conn.Write([]byte(`<iq type='result' id='` + id + `'/>`))
			case strings.Contains(stanza, "jabber:iq:riotgames:roster"):
				_, _ = conn.Write([]byte(`<iq type='result' id='` + id + `'><query xmlns='jabber:iq:riotgames:roster'/></iq>`))
			case strings.Contains(stanza, "jabber:iq:roster"):
				_, _ = conn.Write([]byte(`<iq type='result' id='` + id + `'><query xmlns='jabber:iq:roster'/></iq>`))
			case iqType == "get" || iqType == "set":
				_, _ = conn.Write([]byte(`<iq type='result' id='` + id + `'/>`))
			}
		}

		for {
			stanza, rest, ok := extractXMPPStanza(pending, "presence")
			if !ok {
				break
			}
			pending = rest
			to := xmppAttr(stanza, "to")
			if strings.Contains(to, "@") {
				_, _ = conn.Write([]byte(`<presence from='` + to + `' to='` + jid + `'><x xmlns='http://jabber.org/protocol/muc#user'><item affiliation='owner' role='moderator' jid='` + jid + `'/><status code='110'/><status code='210'/></x></presence>`))
			} else {
				_, _ = conn.Write([]byte(`<presence from='` + jid + `' to='` + jid + `'><show>chat</show><status>` + gn + `#` + tl + `</status></presence>`))
			}
		}

		for {
			stanza, rest, ok := extractXMPPStanza(pending, "message")
			if !ok {
				break
			}
			pending = rest
			to := xmppAttr(stanza, "to")
			msgType := xmppAttr(stanza, "type")
			if msgType == "groupchat" && strings.Contains(to, "@") {
				body := xmppInnerText(stanza, "body")
				if body != "" {
					id := xmppAttr(stanza, "id")
					if id == "" {
						id = fmt.Sprintf("nihon-xmpp-%d", time.Now().UTC().UnixMilli())
					}
					_, _ = conn.Write([]byte(`<message type='groupchat' id='` + id + `' from='` + to + `/` + gn + `' to='` + jid + `'><body>` + body + `</body></message>`))
				}
			}
		}

		if strings.Contains(pending, "</stream:stream>") {
			_, _ = conn.Write([]byte(`</stream:stream>`))
			return
		}
	}
}

func extractXMPPStanza(src, tag string) (stanza, rest string, ok bool) {
	openPrefix := "<" + tag
	idx := strings.Index(src, openPrefix)
	if idx == -1 {
		return "", src, false
	}
	afterPrefix := idx + len(openPrefix)
	if afterPrefix < len(src) {
		ch := src[afterPrefix]
		if ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n' && ch != '>' && ch != '/' {
			return "", src, false
		}
	}
	gt := strings.IndexByte(src[idx:], '>')
	if gt == -1 {
		return "", src, false
	}
	openEnd := idx + gt
	if openEnd > idx && src[openEnd-1] == '/' {
		return src[idx : openEnd+1], src[:idx] + src[openEnd+1:], true
	}
	closeTag := "</" + tag + ">"
	closeIdx := strings.Index(src[openEnd+1:], closeTag)
	if closeIdx == -1 {
		return "", src, false
	}
	end := openEnd + 1 + closeIdx + len(closeTag)
	return src[idx:end], src[:idx] + src[end:], true
}

func xmppAttr(stanza, name string) string {
	for _, quote := range []byte{'\'', '"'} {
		needle := name + "=" + string(quote)
		idx := strings.Index(stanza, needle)
		if idx == -1 {
			continue
		}
		start := idx + len(needle)
		end := strings.IndexByte(stanza[start:], quote)
		if end != -1 {
			return stanza[start : start+end]
		}
	}
	return ""
}

func xmppInnerText(stanza, tag string) string {
	open := "<" + tag + ">"
	close := "</" + tag + ">"
	i := strings.Index(stanza, open)
	if i == -1 {
		return ""
	}
	start := i + len(open)
	j := strings.Index(stanza[start:], close)
	if j == -1 {
		return ""
	}
	return stanza[start : start+j]
}