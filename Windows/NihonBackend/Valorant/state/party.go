package state

import (
	"sync"

	"nihon/backend/Valorant/responses"
)

// Every player has their own party until they join someone else's.
var (
	PartiesMu      sync.Mutex // guards the maps below and the party contents
	parties        = map[string]map[string]any{}
	memberOf       = map[string]string{}
	playerVersions = map[string]int{}
)

// The *Locked functions require PartiesMu.

func (s *State) newParty(id string, a Account) map[string]any {
	d := Defaults()
	vars := map[string]any{"PARTYID": id, "PUUID": a.PUUID, "VERSION": a.Version, "DEPLOY": a.Region + "1",
		"POD": d.GamePod, "LEVEL": d.Level}
	var p map[string]any
	_ = responses.Decode("party/party.json", vars, &p)
	p["Version"] = 1
	p["Members"] = []map[string]any{s.newMember(a)}
	p["Invites"] = []map[string]any{}
	p["Requests"] = []map[string]any{}
	teams := Teams(p)
	for name, list := range teams {
		teams[name] = Objects(list)
	}
	return p
}

func (s *State) newMember(a Account) map[string]any {
	d := Defaults()
	vars := map[string]any{"PUUID": a.PUUID, "POD": d.GamePod, "LEVEL": d.Level, "TIER": d.CompetitiveTier,
		"CARD": d.PlayerCard, "TITLE": d.PlayerTitle}
	if identity, ok := a.Loadout["Identity"].(map[string]any); ok {
		vars["CARD"], vars["TITLE"] = identity["PlayerCardID"], identity["PlayerTitleID"]
	}
	var m map[string]any
	_ = responses.Decode("party/member.json", vars, &m)
	return m
}

// Objects normalises a JSON list to a list of objects.
func Objects(v any) []map[string]any {
	out := []map[string]any{}
	switch list := v.(type) {
	case []map[string]any:
		return list
	case []any:
		for _, e := range list {
			if m, ok := e.(map[string]any); ok {
				out = append(out, m)
			}
		}
	}
	return out
}

// Teams returns the custom game team lists of a party.
func Teams(p map[string]any) map[string]any {
	cgd, _ := p["CustomGameData"].(map[string]any)
	teams, _ := cgd["Membership"].(map[string]any)
	return teams
}

func Bump(p map[string]any) {
	v, _ := p["Version"].(int)
	p["Version"] = v + 1
	for _, m := range Objects(p["Members"]) {
		if sub, _ := m["Subject"].(string); sub != "" {
			BumpPlayerLocked(sub)
		}
	}
}

func PlayerVersionLocked(puuid string) int {
	if v := playerVersions[puuid]; v > 0 {
		return v
	}
	return 1
}

func PlayerVersion(puuid string) int {
	PartiesMu.Lock()
	defer PartiesMu.Unlock()
	return PlayerVersionLocked(puuid)
}

func PartyVersion(id string) int {
	PartiesMu.Lock()
	defer PartiesMu.Unlock()
	if p := parties[id]; p != nil {
		if v, ok := p["Version"].(int); ok && v > 0 {
			return v
		}
	}
	return 1
}

func BumpPlayerLocked(puuids ...string) {
	for _, puuid := range puuids {
		if puuid == "" {
			continue
		}
		if playerVersions[puuid] < 1 {
			playerVersions[puuid] = 1
		}
		playerVersions[puuid]++
	}
}

func (s *State) PartyOfLocked(puuid string) (string, map[string]any) {
	if id, ok := memberOf[puuid]; ok {
		return id, parties[id]
	}
	id := NewID()
	parties[id] = s.newParty(id, s.Get(puuid))
	memberOf[puuid] = id
	return id, parties[id]
}

func PartyByIDLocked(id string) map[string]any { return parties[id] }

func (s *State) PartyID(puuid string) string {
	PartiesMu.Lock()
	defer PartiesMu.Unlock()
	id, _ := s.PartyOfLocked(puuid)
	return id
}

func PartyMembersLocked(id string) []string {
	var out []string
	if p := parties[id]; p != nil {
		for _, m := range Objects(p["Members"]) {
			sub, _ := m["Subject"].(string)
			out = append(out, sub)
		}
	}
	return out
}

func PartyMembers(id string) []string {
	PartiesMu.Lock()
	defer PartiesMu.Unlock()
	return PartyMembersLocked(id)
}
