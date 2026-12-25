package state

import "strings"

// MoveToTeamLocked puts a player in one team and removes them from the others.
// An empty team only removes.
func MoveToTeamLocked(p map[string]any, puuid, team string) {
	teams := Teams(p)
	targetKey := team
	for name, v := range teams {
		kept := []map[string]any{}
		for _, e := range Objects(v) {
			if e["Subject"] != puuid {
				kept = append(kept, e)
			}
		}
		teams[name] = kept
		if team != "" && strings.EqualFold(name, team) {
			targetKey = name
		}
	}
	if targetKey != "" && teams != nil {
		teams[targetKey] = append(Objects(teams[targetKey]), map[string]any{"Subject": puuid})
	}
}

// LeavePartyLocked removes a player and returns the ID of the party they left.
func LeavePartyLocked(puuid string) string {
	id, ok := memberOf[puuid]
	if !ok {
		return ""
	}
	delete(memberOf, puuid)
	p := parties[id]
	kept, owner := []map[string]any{}, false
	for _, m := range Objects(p["Members"]) {
		if m["Subject"] != puuid {
			kept = append(kept, m)
			owner = owner || m["IsOwner"] == true
		}
	}
	if len(kept) == 0 {
		delete(parties, id)
		BumpPlayerLocked(puuid)
		return id
	}
	if !owner {
		kept[0]["IsOwner"] = true
	}
	p["Members"] = kept
	MoveToTeamLocked(p, puuid, "")
	Bump(p)
	BumpPlayerLocked(puuid)
	return id
}

// JoinPartyLocked moves a player into a party. No invite is required.
func (s *State) JoinPartyLocked(puuid, id string) (old string, joined bool) {
	p := parties[id]
	if p == nil || memberOf[puuid] == id || len(PartyMembersLocked(id)) >= Defaults().MaxPartySize {
		return "", false
	}
	removeEntry(p, "Invites", "Subject", puuid)
	removeEntry(p, "Requests", "RequestedBySubject", puuid)
	old = LeavePartyLocked(puuid)
	me := s.newMember(s.Get(puuid))
	me["IsOwner"], me["IsReady"] = false, true
	p["Members"] = append(Objects(p["Members"]), me)
	memberOf[puuid] = id
	MoveToTeamLocked(p, puuid, "teamOne")
	Bump(p)
	return old, true
}
