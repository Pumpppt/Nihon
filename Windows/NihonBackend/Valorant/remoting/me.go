package remoting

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
		"pid": puuid + "@" + chatDomain, "product": "valorant", "puuid": puuid,
		"region": chatRegion, "state": st,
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
