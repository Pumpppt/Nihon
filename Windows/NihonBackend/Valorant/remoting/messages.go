package remoting

import (
	"fmt"
	"net/http"
	"nihon/backend/Valorant/routes"
	"nihon/backend/Valorant/state"
	"strings"
	"time"
)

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
	req := routes.Body(r)
	str := func(k string) string { return routes.Str(req, k) }

	me := srv.profile(puuid)
	cid := str("cid")
	if cid == "" {
		cid = defaultCID
	}
	if cid == "" {
		cid = me.partyID + "@ares-parties." + me.domain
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
	case strings.Contains(cid, "@ares-pregame"), strings.Contains(cid, "@ares-coregame"):
		room := stripPID(cid)
		room = strings.TrimSuffix(room, "-blue")
		room = strings.TrimSuffix(room, "-red")
		for _, id := range routes.ActiveMatchPlayers(room) {
			targets[id] = cid
		}
	case !strings.Contains(cid, "@ares-"):
		kind = "chat"
		if other, ok := srv.findProfile(cid, "", ""); ok {
			targets[other.puuid] = puuid + "@" + me.domain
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
			"id": msgID, "mid": msgID, "name": me.gn, "pid": puuid + "@" + me.domain,
			"puuid": puuid, "read": who == puuid, "region": me.region,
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
			srv.openConversation(who, newConversation(room, "chat", other.gn, other.tl, "", me.region))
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
