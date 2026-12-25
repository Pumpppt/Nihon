package state

import "time"

// removeEntry drops the entries of p[list] whose field equals value.
func removeEntry(p map[string]any, list, field, value string) (removed map[string]any) {
	kept := []map[string]any{}
	for _, e := range Objects(p[list]) {
		if e[field] == value {
			removed = e
		} else {
			kept = append(kept, e)
		}
	}
	p[list] = kept
	return removed
}

func stamped(p map[string]any, list string, entry map[string]any) {
	now := time.Now().UTC().Format("2006-01-02T15:04:05.000Z")
	entry["ID"], entry["PartyID"], entry["CreatedAt"], entry["RefreshedAt"], entry["ExpiresIn"] = NewID(), p["ID"], now, now, 300000
	p[list] = append(Objects(p[list]), entry)
	Bump(p)
}

func InviteLocked(id, from, to string) bool {
	p := parties[id]
	if p == nil || from == to || memberOf[to] == id {
		return false
	}
	removeEntry(p, "Invites", "Subject", to)
	removeEntry(p, "Requests", "RequestedBySubject", to) // inviting answers a request
	stamped(p, "Invites", map[string]any{"Subject": to, "InvitedBySubject": from})
	BumpPlayerLocked(to)
	return true
}

func DeclineLocked(id, inviteID string) (invitee string) {
	if p := parties[id]; p != nil {
		invitee, _ = removeEntry(p, "Invites", "ID", inviteID)["Subject"].(string)
		Bump(p)
		BumpPlayerLocked(invitee)
	}
	return invitee
}

func RequestJoinLocked(id, from string, subjects []string) bool {
	p := parties[id]
	if p == nil || memberOf[from] == id {
		return false
	}
	if len(subjects) == 0 {
		subjects = []string{from}
	}
	removeEntry(p, "Requests", "RequestedBySubject", from)
	stamped(p, "Requests", map[string]any{"RequestedBySubject": from, "Subjects": subjects})
	BumpPlayerLocked(from)
	return true
}

func DeclineRequestLocked(id, requestID string) (requester string) {
	p := parties[id]
	if p == nil {
		return ""
	}
	removed := removeEntry(p, "Requests", "ID", requestID)
	if removed == nil {
		return ""
	}
	requester, _ = removed["RequestedBySubject"].(string)
	Bump(p)
	BumpPlayerLocked(requester)
	return requester
}

func InvitesForLocked(puuid string) []map[string]any {
	out := []map[string]any{}
	for _, p := range parties {
		for _, inv := range Objects(p["Invites"]) {
			if inv["Subject"] == puuid {
				out = append(out, inv)
			}
		}
	}
	return out
}

func RequestRequesterLocked(id, requestID string) string {
	p := parties[id]
	if p == nil {
		return ""
	}
	for _, req := range Objects(p["Requests"]) {
		if req["ID"] == requestID {
			requester, _ := req["RequestedBySubject"].(string)
			return requester
		}
	}
	return ""
}

// HasPendingRequestFromPartyLocked reports whether caller's current party
// already has a pending join request from any member of targetPartyID.
func HasPendingRequestFromPartyLocked(caller, targetPartyID string) (string, bool) {
	myPartyID := memberOf[caller]
	myParty := parties[myPartyID]
	if myParty == nil || myPartyID == targetPartyID {
		return "", false
	}
	for _, req := range Objects(myParty["Requests"]) {
		requester, _ := req["RequestedBySubject"].(string)
		if requester != "" && memberOf[requester] == targetPartyID {
			return requester, true
		}
	}
	return "", false
}

func RequestsForLocked(puuid string) []map[string]any {
	out := []map[string]any{}
	for _, p := range parties {
		for _, req := range Objects(p["Requests"]) {
			match := req["RequestedBySubject"] == puuid
			if !match {
				if subs, ok := req["Subjects"].([]string); ok {
					for _, s := range subs {
						if s == puuid {
							match = true
							break
						}
					}
				}
			}
			if match {
				out = append(out, req)
			}
		}
	}
	return out
}
