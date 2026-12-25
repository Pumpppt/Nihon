package remoting

func (srv *Server) buildFriendsPayload(puuid, gn, tl string) map[string]any {
	friends, _, _, _ := sharedSocialStore.Snapshot(puuid, gn, tl)
	out := make([]map[string]any, 0, len(friends))
	for _, f := range friends {
		pid := f.PID
		if pid == "" {
			pid = f.PUUID + "@" + chatDomain
		}
		out = append(out, map[string]any{
			"puuid":          f.PUUID,
			"game_name":      f.GameName,
			"game_tag":       f.GameTag,
			"name":           f.Name,
			"display_name":   f.GameName,
			"pid":            pid,
			"region":         f.Region,
			"note":           f.Note,
			"group":          "Friends",
			"display_group":  "",
			"activePlatform": "riot",
			"subscription":   "both",
		})
	}
	return map[string]any{"friends": out}
}

func (srv *Server) buildFriendRequestsPayload(puuid, gn, tl string) map[string]any {
	_, reqs, _, _ := sharedSocialStore.Snapshot(puuid, gn, tl)
	out := make([]map[string]any, 0, len(reqs))
	for _, r := range reqs {
		pid := r.PID
		if pid == "" {
			pid = r.PUUID + "@" + chatDomain
		}
		out = append(out, map[string]any{
			"id":           r.ID,
			"puuid":        r.PUUID,
			"game_name":    r.GameName,
			"game_tag":     r.GameTag,
			"name":         r.Name,
			"display_name": r.GameName,
			"pid":          pid,
			"region":       r.Region,
			"direction":    r.Direction,
			"subscription": r.Subscription,
			"timestamp":    r.Timestamp,
		})
	}
	return map[string]any{"requests": out}
}
