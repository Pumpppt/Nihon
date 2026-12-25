package remoting

import (
	"maps"
	"net/http"
	"strings"

	"nihon/backend/Valorant/routes"
)

func handleChat(c *call) (int, bool, bool) {
	srv, r, p, me := c.srv, c.r, c.p, c.id.puuid
	done := func(status int, handled bool) (int, bool, bool) { return status, handled, true }
	post := r.Method == http.MethodPost || r.Method == http.MethodPut
	switch {
	case p == "/chat/v2/me" || p == "/chat/v3/me":
		return done(c.me(post))

	case strings.HasPrefix(p, "/chat/v6/conversations"), strings.HasPrefix(p, "/chat/v4/conversations"), strings.HasPrefix(p, "/chat/v3/conversations"):
		return done(c.conversations())

	case strings.HasPrefix(p, "/chat/v5/participants"):
		return done(c.send(map[string]any{"participants": srv.listParticipants(me, r.URL.Query().Get("cid"))}))

	case strings.HasPrefix(p, "/chat/v6/messages"), strings.HasPrefix(p, "/chat/v5/messages"):
		if r.Method == http.MethodPost {
			return done(c.send(map[string]any{"messages": []any{srv.handlePostChatMessage(r, me, "")}}))
		}
		return done(c.send(map[string]any{"messages": srv.getChatMessages(me, r.URL.Query().Get("cid"))}))
	}
	return 0, false, false
}

func (c *call) me(update bool) (int, bool) {
	srv, me := c.srv, c.id.puuid
	if c.r.Method == http.MethodDelete {
		srv.chatMu.Lock()
		delete(srv.meState, me)
		srv.chatMu.Unlock()
		return c.noContent()
	}
	if !update {
		return c.send(srv.buildMePayload(me, c.id.gn, c.id.tl))
	}
	body := routes.Body(c.r)
	srv.chatMu.Lock()
	if srv.meState[me] == nil {
		srv.meState[me] = map[string]any{}
	}
	maps.Copy(srv.meState[me], body)
	availability, _ := srv.meState[me]["availability"].(string)
	srv.chatMu.Unlock()
	if availability != "" {
		sharedSocialStore.SetOfflineOverride(me, c.id.gn, c.id.tl, strings.EqualFold(availability, "offline"))
	}
	payload := srv.buildMePayload(me, c.id.gn, c.id.tl)
	srv.emitTo(me, "OnJsonApiEvent_chat_v2_me", "/chat/v2/me", payload)
	srv.emitTo(me, "OnJsonApiEvent_chat_v3_me", "/chat/v3/me", payload)
	srv.pushSocialWAMPUpdates()
	return c.send(payload)
}

func (c *call) conversations() (int, bool) {
	srv, r, p, me := c.srv, c.r, c.p, c.id.puuid
	if strings.HasSuffix(p, "/messages") {
		cid := srv.extractConversationID(p, c.id.partyID)
		if r.Method == http.MethodPost {
			return c.send(map[string]any{"messages": []any{srv.handlePostChatMessage(r, me, cid)}})
		}
		return c.send(map[string]any{"messages": srv.getChatMessages(me, cid)})
	}
	switch r.Method {
	case http.MethodDelete:
		kind, cid := r.URL.Query().Get("type"), r.URL.Query().Get("cid")
		if kind == "" || cid == "" {
			body := routes.Body(r)
			if cid == "" {
				cid = routes.Str(body, "cid")
			}
			if kind == "" {
				kind = routes.Str(body, "type")
			}
		}
		srv.handleDeleteConversations(me, p, kind, cid)
		return c.noContent()
	case http.MethodPost:
		return c.send(srv.handleCreateConversation(r, me, c.id.partyID))
	}
	filter := ""
	for _, domain := range []string{"ares-pregame", "ares-coregame", "ares-parties"} {
		if strings.Contains(p, domain) {
			filter = domain
			break
		}
	}
	return c.send(map[string]any{"conversations": srv.listConversations(me, filter)})
}
