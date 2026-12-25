package remoting

import (
	"nihon/backend/Valorant/state"
	"time"
)

func (srv *Server) buildPresencesPayload(puuid, gn, tl, partyID, ver string, lvl int) map[string]any {
	friends, _, _, offlineMap := sharedSocialStore.Snapshot(puuid, gn, tl)
	myKey := accountBucketKey(puuid)
	local := srv.buildLocalPresence(puuid, gn, tl, partyID, ver, lvl)
	if offlineMap[myKey] {
		local["state"] = "offline"
	}
	list := []map[string]any{local}
	for _, f := range friends {
		pid := f.PID
		if pid == "" {
			pid = f.PUUID + "@" + chatDomain
		}
		entry := map[string]any{
			"actor": nil, "basic": "", "details": nil,
			"game_name": f.GameName, "game_tag": f.GameTag, "location": nil, "msg": "",
			"name": f.Name, "patchline": "live", "pid": pid,
			"platform": "riot", "private": "", "privateJwt": nil,
			"product": "valorant", "puuid": f.PUUID, "region": chatRegion,
			"resource": "RC-NIHON", "state": "offline", "summary": "",
			"time": time.Now().UTC().UnixMilli(),
		}
		if srv.isOnline(f.PUUID) {
			other := srv.buildLocalPresence(f.PUUID, f.GameName, f.GameTag, srv.profile(f.PUUID).partyID, ver, lvl)
			entry["state"], entry["private"] = other["state"], other["private"]
		}
		list = append(list, entry)
	}
	// party members need a presence too, friends or not
	for _, id := range state.PartyMembers(partyID) {
		listed := false
		for _, e := range list {
			listed = listed || e["puuid"] == id
		}
		if !listed {
			p := srv.profile(id)
			list = append(list, srv.buildLocalPresence(p.puuid, p.gn, p.tl, partyID, ver, lvl))
		}
	}
	return map[string]any{"presences": list}
}
