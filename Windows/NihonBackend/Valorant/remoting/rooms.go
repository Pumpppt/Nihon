package remoting

import (
	"encoding/json"
	"fmt"
	"net/http"
	"strings"
	"time"

	"nihon/backend/Valorant/state"
)

// Conversations and messages are stored per player: one direct message has a
// different cid on each side (the other player's pid).

func newConversation(cid, kind, gn, tl, password, region string) map[string]any {
	return map[string]any{
		"cid": cid, "direct_messages": kind == "chat", "game_name": gn, "game_tag": tl,
		"inviter": "", "is_muted": false, "last_message": nil, "mid": "",
		"mutedRestriction": false, "name": "", "password": password, "pid": "",
		"global_readership": false, "message_history": true, "muted": false,
		"targetRegion": region, "type": kind, "unread_count": 0,
		"uiState": map[string]any{"changedSinceHidden": false, "hidden": false},
	}
}

func (srv *Server) sendTo(puuid, topic, uri, eventType string, data any) {
	srv.wampMu.RLock()
	var mine []*wampClient
	for c := range srv.wampClients {
		if stripPID(c.puuid) == stripPID(puuid) {
			mine = append(mine, c)
		}
	}
	srv.wampMu.RUnlock()
	for _, c := range mine {
		c.emit(topic, uri, eventType, data)
	}
}

// openConversation stores a conversation for one player and announces it once.
func (srv *Server) openConversation(puuid string, conv map[string]any) {
	cid, _ := conv["cid"].(string)
	srv.chatMu.Lock()
	if srv.conversations[puuid] == nil {
		srv.conversations[puuid] = map[string]map[string]any{}
	}
	_, existed := srv.conversations[puuid][cid]
	srv.conversations[puuid][cid] = conv
	srv.chatMu.Unlock()
	if !existed {
		srv.sendTo(puuid, "OnJsonApiEvent_chat_v6_conversations", chatScopedURI("/chat/v6/conversations", cid), "Create",
			map[string]any{"conversations": []map[string]any{conv}})
	}
}

func (srv *Server) handleCreateConversation(r *http.Request, puuid, partyID string) map[string]any {
	var req map[string]any
	_ = json.NewDecoder(r.Body).Decode(&req)
	str := func(k string) string { v, _ := req[k].(string); return v }

	region := str("targetRegion")
	cid := str("cid")
	if cid == "" {
		id, domain := str("id"), str("domain")
		if id == "" {
			id = partyID
		}
		if domain == "" {
			domain = "ares-parties"
		}
		if region == "" {
			region = "eu1"
		}
		cid = fmt.Sprintf("%s@%s.%s.pvp.net", id, domain, region)
	}
	kind := str("type")
	if kind == "" {
		kind = "chat"
		if strings.Contains(cid, "@ares-") {
			kind = "groupchat"
		}
	}
	conv := newConversation(cid, kind, str("game_name"), str("game_tag"), str("password"), region)
	srv.openConversation(puuid, conv)
	srv.sendParticipants(puuid, cid)
	return conv
}

func (srv *Server) handleDeleteConversations(puuid, path, queryType, queryCid string) {
	srv.chatMu.Lock()
	var removed []map[string]any
	for cid, conv := range srv.conversations[puuid] {
		skip := (queryCid != "" && cid != queryCid) || (queryType != "" && !strings.Contains(cid, queryType))
		for _, domain := range []string{"ares-pregame", "ares-coregame", "ares-parties"} {
			skip = skip || (strings.Contains(path, domain) && !strings.Contains(cid, domain))
		}
		if !skip {
			removed = append(removed, conv)
			delete(srv.conversations[puuid], cid)
		}
	}
	srv.chatMu.Unlock()
	for _, conv := range removed {
		cid, _ := conv["cid"].(string)
		srv.sendTo(puuid, "OnJsonApiEvent_chat_v6_conversations", "/chat/v6/conversations/"+cid, "Delete", conv)
	}
}

func (srv *Server) listConversations(puuid, filter string) []map[string]any {
	srv.chatMu.Lock()
	defer srv.chatMu.Unlock()
	out := []map[string]any{}
	for cid, conv := range srv.conversations[puuid] {
		if filter == "" || strings.Contains(cid, filter) {
			out = append(out, conv)
		}
	}
	return out
}

func (srv *Server) participantsOf(puuid, cid string) []map[string]any {
	var ids []string
	switch {
	case strings.Contains(cid, "@ares-parties"):
		ids = state.PartyMembers(stripPID(cid))
	case !strings.Contains(cid, "@ares-"):
		ids = []string{puuid}
		if other, ok := srv.findProfile(cid, "", ""); ok {
			ids = append(ids, other.puuid)
		}
	}
	out := []map[string]any{}
	for _, id := range ids {
		p := srv.profile(id)
		out = append(out, map[string]any{
			"activePlatform": "riot", "cid": cid, "game_name": p.gn, "game_tag": p.tl, "muted": false,
			"name": p.gn, "pid": p.puuid + "@eu1.pvp.net", "puuid": p.puuid, "region": "eu1",
		})
	}
	return out
}

func (srv *Server) listParticipants(puuid, cid string) []map[string]any {
	out := []map[string]any{}
	for _, conv := range srv.listConversations(puuid, "") {
		if id, _ := conv["cid"].(string); cid == "" || id == cid {
			out = append(out, srv.participantsOf(puuid, id)...)
		}
	}
	return out
}

func (srv *Server) sendParticipants(puuid, cid string) {
	srv.sendTo(puuid, "OnJsonApiEvent_chat_v5_participants", chatScopedURI("/chat/v5/participants", cid), "Update",
		map[string]any{"participants": srv.participantsOf(puuid, cid)})
}

func (srv *Server) getChatMessages(puuid, cid string) []map[string]any {
	srv.chatMu.Lock()
	defer srv.chatMu.Unlock()
	out := []map[string]any{}
	for _, m := range srv.chatMessages[puuid] {
		if cid == "" || m["cid"] == cid {
			out = append(out, m)
		}
	}
	return out
}

func (srv *Server) handlePostChatMessage(r *http.Request, puuid, defaultCID string) map[string]any {
	var req map[string]any
	_ = json.NewDecoder(r.Body).Decode(&req)
	str := func(k string) string { v, _ := req[k].(string); return v }

	me := srv.profile(puuid)
	cid := str("cid")
	if cid == "" {
		cid = defaultCID
	}
	if cid == "" {
		cid = me.partyID + "@ares-parties.eu1.pvp.net"
	}
	text := str("message")
	if text == "" {
		text = str("body")
	}

	// Who gets a copy, and under which cid.
	targets := map[string]string{puuid: cid}
	kind := "groupchat"
	switch {
	case strings.Contains(cid, "@ares-parties"):
		for _, id := range state.PartyMembers(stripPID(cid)) {
			targets[id] = cid
		}
	case !strings.Contains(cid, "@ares-"):
		kind = "chat"
		if other, ok := srv.findProfile(cid, "", ""); ok {
			targets[other.puuid] = puuid + "@eu1.pvp.net"
		}
	}
	if t := str("type"); t != "" {
		kind = t
	}

	now := time.Now().UTC()
	srv.chatMu.Lock()
	srv.chatMsgSeq++
	msgID := fmt.Sprintf("nihon-msg-%d-%d", now.UnixMilli(), srv.chatMsgSeq)
	srv.chatMu.Unlock()

	var mine map[string]any
	for who, room := range targets {
		msg := map[string]any{
			"body": text, "cid": room, "game_name": me.gn, "game_tag": me.tl,
			"id": msgID, "mid": msgID, "name": me.gn, "pid": puuid + "@eu1.pvp.net",
			"puuid": puuid, "read": who == puuid, "region": "eu1",
			"time": fmt.Sprintf("%d", now.UnixMilli()), "type": kind,
		}
		if who == puuid {
			mine = msg
		}
		if kind == "chat" {
			other := me
			if who == puuid {
				other, _ = srv.findProfile(room, "", "")
			}
			srv.openConversation(who, newConversation(room, "chat", other.gn, other.tl, "", "eu1"))
			srv.sendParticipants(who, room)
		}
		srv.chatMu.Lock()
		history := append(srv.chatMessages[who], msg)
		if len(history) > 200 {
			history = history[len(history)-200:]
		}
		srv.chatMessages[who] = history
		srv.chatMu.Unlock()

		payload := map[string]any{"messages": []map[string]any{msg}}
		for _, v := range []string{"v5", "v6"} {
			srv.sendTo(who, "OnJsonApiEvent_chat_"+v+"_messages", chatScopedURI("/chat/"+v+"/messages", room), "Update", payload)
		}
	}
	return mine
}

// partyChanged tells the affected windows to reload their party.
func (srv *Server) partyChanged(partyIDs, puuids []string) {
	seen := map[string]bool{}
	for _, puuid := range puuids {
		if seen[puuid] {
			continue
		}
		seen[puuid] = true
		resources := []string{"players/" + puuid}
		for _, id := range partyIDs {
			if id != "" {
				resources = append(resources, "parties/"+id)
			}
		}
		for _, res := range resources {
			resource := "ares-parties/parties/v1/" + res
			now := time.Now()
			srv.sendTo(puuid, "OnJsonApiEvent_riot-messaging-service_v1_message", "/riot-messaging-service/v1/message/"+resource, "Create", map[string]any{
				"ackRequired": false, "id": fmt.Sprintf("party-%d", now.UnixNano()), "payload": "",
				"resource": resource, "service": "parties", "timestamp": now.UnixMilli(), "version": fmt.Sprintf("%d", now.UnixNano()),
			})
		}
	}
	srv.pushSocialWAMPUpdates()
}
