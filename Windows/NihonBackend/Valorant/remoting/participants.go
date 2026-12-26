package remoting

import (
	"nihon/backend/Valorant/routes"
	"nihon/backend/Valorant/state"
	"strings"
)

func (srv *Server) participantsOf(puuid, cid string) []map[string]any {
	var ids []string
	switch {
	case strings.Contains(cid, "@ares-parties"):
		ids = state.PartyMembers(stripPID(cid))
	case strings.Contains(cid, "@ares-pregame"), strings.Contains(cid, "@ares-coregame"):
		room := stripPID(cid)
		room = strings.TrimSuffix(room, "-blue")
		room = strings.TrimSuffix(room, "-red")
		ids = routes.ActiveMatchPlayers(room)
		if len(ids) == 0 {
			ids = []string{puuid}
		}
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
			"name": p.gn, "pid": p.puuid + "@" + p.domain, "puuid": p.puuid, "region": p.region,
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
