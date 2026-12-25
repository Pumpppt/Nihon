package remoting

import (
	"encoding/base64"
	"nihon/backend/Valorant/responses"
	"nihon/backend/Valorant/state"
	"time"
)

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
		d := state.Defaults()
		privRaw = base64.StdEncoding.EncodeToString(responses.Render("chat/presence-private.json", map[string]any{
			"PARTYID": partyID, "VERSION": ver, "LEVEL": lvl, "CARD": d.PlayerCard, "TITLE": d.PlayerTitle, "TIER": d.CompetitiveTier,
		}))
	}

	return map[string]any{
		"actor": nil, "basic": "", "details": nil,
		"game_name": gn, "game_tag": tl, "location": nil, "msg": statusMsg,
		"name": gn, "patchline": "live", "pid": puuid + "@" + chatDomain,
		"platform": "riot", "private": privRaw,
		"privateJwt": nil, "product": "valorant", "puuid": puuid,
		"region": chatRegion, "resource": "RC-NIHON", "state": st,
		"summary": "", "time": time.Now().UTC().UnixMilli(),
	}
}
