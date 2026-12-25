package remoting

import (
	"encoding/json"
	"fmt"
	"net/http"
	"strings"
)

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
			region = srv.State.Get(puuid).Region + "1"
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
