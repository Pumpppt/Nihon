package state

import (
	"crypto/sha1"
	"fmt"
	"sync"
	"time"
)

// Every player has their own party until they join someone else's.
var (
	PartiesMu sync.Mutex // guards the maps below and the party contents
	parties   = map[string]map[string]any{}
	memberOf  = map[string]string{}
	partySeq  int
)

// newID returns a UUID-shaped ID, like the ones the real service uses.
func newID(seed string) string {
	h := sha1.Sum([]byte(fmt.Sprintf("%s/%d", seed, time.Now().UnixNano())))
	return fmt.Sprintf("%x-%x-%x-%x-%x", h[0:4], h[4:6], h[6:8], h[8:10], h[10:16])
}

// The *Locked functions require PartiesMu.

func PartyOfLocked(puuid, version string) (string, map[string]any) {
	if id, ok := memberOf[puuid]; ok {
		return id, parties[id]
	}
	partySeq++
	h := sha1.Sum([]byte(fmt.Sprintf("%s/%d/%d", puuid, partySeq, time.Now().UnixNano())))
	id := fmt.Sprintf("%x-%x-%x-%x-%x", h[0:4], h[4:6], h[6:8], h[8:10], h[10:16])
	parties[id] = defaultParty(id, puuid, version)
	memberOf[puuid] = id
	return id, parties[id]
}

func PartyByIDLocked(id string) map[string]any { return parties[id] }

func PartyID(puuid, version string) string {
	PartiesMu.Lock()
	defer PartiesMu.Unlock()
	id, _ := PartyOfLocked(puuid, version)
	return id
}

func PartyMembersLocked(id string) []string {
	var out []string
	if p := parties[id]; p != nil {
		members, _ := p["Members"].([]map[string]any)
		for _, m := range members {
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

func bump(p map[string]any) {
	v, _ := p["Version"].(int)
	p["Version"] = v + 1
}

func teamOne(p map[string]any, puuid string, add bool) {
	cgd, _ := p["CustomGameData"].(map[string]any)
	teams, _ := cgd["Membership"].(map[string]any)
	for name, v := range teams {
		list, ok := v.([]map[string]any)
		if !ok {
			continue
		}
		kept := []map[string]any{}
		for _, e := range list {
			if e["Subject"] != puuid {
				kept = append(kept, e)
			}
		}
		teams[name] = kept
	}
	if add {
		list, _ := teams["teamOne"].([]map[string]any)
		teams["teamOne"] = append(list, map[string]any{"Subject": puuid})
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
	members, _ := p["Members"].([]map[string]any)
	kept := []map[string]any{}
	owner := false
	for _, m := range members {
		if m["Subject"] != puuid {
			kept = append(kept, m)
			owner = owner || m["IsOwner"] == true
		}
	}
	if len(kept) == 0 {
		delete(parties, id)
		return id
	}
	if !owner {
		kept[0]["IsOwner"] = true
	}
	p["Members"] = kept
	teamOne(p, puuid, false)
	bump(p)
	return id
}

// JoinPartyLocked moves a player into a party they hold an invite for (or that
// is open). It returns the party they came from.
func JoinPartyLocked(puuid, id, version string) (string, bool) {
	p := parties[id]
	if p == nil || memberOf[puuid] == id || len(PartyMembersLocked(id)) >= 5 {
		return "", false
	}
	if !removeInvite(p, "", puuid) && p["Accessibility"] != "OPEN" {
		return "", false
	}
	old := LeavePartyLocked(puuid)
	me := defaultParty(id, puuid, version)["Members"].([]map[string]any)[0]
	me["IsOwner"], me["IsReady"] = false, false
	members, _ := p["Members"].([]map[string]any)
	p["Members"] = append(members, me)
	memberOf[puuid] = id
	teamOne(p, puuid, true)
	bump(p)
	return old, true
}

func InviteLocked(id, from, to string) bool {
	p := parties[id]
	if p == nil || from == to || memberOf[to] == id {
		return false
	}
	removeInvite(p, "", to)
	removeRequest(p, "", to) // inviting someone answers their request
	now := time.Now().UTC()
	list, _ := p["Invites"].([]map[string]any)
	p["Invites"] = append(list, map[string]any{
		"ID": newID(to), "PartyID": id,
		"Subject": to, "InvitedBySubject": from,
		"CreatedAt": now.Format(time.RFC3339), "RefreshedAt": now.Format(time.RFC3339), "ExpiresIn": 300,
	})
	bump(p)
	return true
}

func DeclineLocked(id, inviteID string) (invitee string) {
	p := parties[id]
	if p == nil {
		return ""
	}
	list, _ := p["Invites"].([]map[string]any)
	for _, inv := range list {
		if inv["ID"] == inviteID {
			invitee, _ = inv["Subject"].(string)
		}
	}
	removeInvite(p, inviteID, "")
	bump(p)
	return invitee
}

func removeInvite(p map[string]any, inviteID, subject string) (found bool) {
	list, _ := p["Invites"].([]map[string]any)
	var kept []map[string]any
	for _, inv := range list {
		if inv["ID"] == inviteID || inv["Subject"] == subject {
			found = true
		} else {
			kept = append(kept, inv)
		}
	}
	p["Invites"] = kept
	return found
}

func InvitesForLocked(puuid string) []map[string]any {
	var out []map[string]any
	for _, p := range parties {
		list, _ := p["Invites"].([]map[string]any)
		for _, inv := range list {
			if inv["Subject"] == puuid {
				out = append(out, inv)
			}
		}
	}
	return out
}

// RequestJoinLocked records that a player asks to join a party.
func RequestJoinLocked(id, from string) bool {
	p := parties[id]
	if p == nil || memberOf[from] == id {
		return false
	}
	removeRequest(p, "", from)
	now := time.Now().UTC()
	list, _ := p["Requests"].([]any)
	p["Requests"] = append(list, map[string]any{
		"ID": newID(from), "PartyID": id,
		"RequestedBySubject": from, "Subjects": []string{from},
		"CreatedAt": now.Format(time.RFC3339), "RefreshedAt": now.Format(time.RFC3339), "ExpiresIn": 300,
	})
	bump(p)
	return true
}

func DeclineRequestLocked(id, requestID string) bool {
	p := parties[id]
	if p == nil || !removeRequest(p, requestID, "") {
		return false
	}
	bump(p)
	return true
}

func removeRequest(p map[string]any, requestID, from string) (found bool) {
	list, _ := p["Requests"].([]any)
	kept := []any{}
	for _, v := range list {
		req, _ := v.(map[string]any)
		if req["ID"] == requestID || req["RequestedBySubject"] == from {
			found = true
		} else {
			kept = append(kept, v)
		}
	}
	p["Requests"] = kept
	return found
}
