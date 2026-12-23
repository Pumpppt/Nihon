package routes

import (
	"log"
	"net/http"
	"strings"

	"nihon/backend/Valorant/state"
)

// CallerHeader carries the PUUID of the game window that sent a request.
const CallerHeader = "X-Nihon-Puuid"

// OnPartyChange is told which players need to reload which parties.
var OnPartyChange = func(partyIDs, puuids []string) {}

func handleParty(s *state.State, w http.ResponseWriter, r *http.Request, p string) (string, string, bool) {
	isPlayers := strings.HasPrefix(p, "/parties/v1/players/")
	isParty := strings.HasPrefix(p, "/parties/v1/parties/") && p != "/parties/v1/parties/customgameconfigs"
	if !isPlayers && !isParty {
		return handlePartyView(s, w, r, p)
	}

	s.Mu.RLock()
	caller, version := s.PUUID, s.Version
	profiles := map[string]string{} // lower-case "name#tag" -> PUUID
	for id, prof := range s.Profiles {
		profiles[strings.ToLower(prof.GameName+"#"+prof.TagLine)] = id
	}
	profiles[strings.ToLower(s.GameName+"#"+s.TagLine)] = s.PUUID
	region := s.Region
	s.Mu.RUnlock()
	if h := r.Header.Get(CallerHeader); h != "" {
		caller = h
	}

	seg := strings.Split(strings.Trim(p, "/"), "/") // parties v1 players|parties id ...
	if len(seg) < 4 {
		return "", "", false
	}

	var changed, notify []string
	state.PartiesMu.Lock()
	defer func() {
		if r.Method != http.MethodGet {
			for _, id := range changed {
				log.Printf("[PARTY] result party=%s members=%v", id, state.PartyMembersLocked(id))
			}
		}
		for _, id := range changed {
			notify = append(notify, state.PartyMembersLocked(id)...)
		}
		state.PartiesMu.Unlock()
		if len(changed) > 0 {
			OnPartyChange(changed, notify)
		}
	}()

	myID, myParty := state.PartyOfLocked(caller, version)
	if r.Method != http.MethodGet {
		log.Printf("[PARTY] %s %s caller=%s callerParty=%s", r.Method, p, caller, myID)
	}
	done := func(key string, payload any) (string, string, bool) {
		state.WriteJSON(w, http.StatusOK, payload)
		return key, "Valorant GLZ", true
	}
	player := func(puuid string) map[string]any {
		id, _ := state.PartyOfLocked(puuid, version)
		return map[string]any{
			"Subject": puuid, "Version": 1, "CurrentPartyID": id,
			"Invites": state.InvitesForLocked(puuid), "Requests": []any{},
			"PlatformInfo": map[string]any{"platformType": "PC", "platformOS": "Windows", "platformOSVersion": "10.0.26300.1.256.64bit", "platformChipset": "Unknown"},
		}
	}

	if isPlayers {
		target := seg[3]
		switch {
		case len(seg) >= 6 && seg[4] == "joinparty":
			if old, ok := state.JoinPartyLocked(target, seg[5], version); ok {
				changed, notify = []string{old, seg[5]}, []string{target}
			}
		case r.Method == http.MethodDelete: // leave, or kick
			old := state.LeavePartyLocked(target)
			id, _ := state.PartyOfLocked(target, version)
			changed, notify = []string{old, id}, []string{target}
		}
		return done(r.Method+" /parties/v1/players/{puuid}", player(target))
	}

	id := seg[3]
	party := state.PartyByIDLocked(id)
	if party == nil {
		// A request or invite aimed at a party that is gone must not land on
		// the caller's own party. Push a reload, since their view is stale.
		if len(seg) > 4 && (seg[4] == "request" || seg[4] == "invites") {
			changed, notify = []string{myID}, []string{caller}
			state.WriteJSON(w, http.StatusNotFound, map[string]any{
				"httpStatus": http.StatusNotFound, "errorCode": "RESOURCE_NOT_FOUND", "message": "Party not found",
			})
			return r.Method + " " + p, "Valorant GLZ", true
		}
		id, party = myID, myParty
	}
	switch {
	case len(seg) == 5 && seg[4] == "request" && r.Method == http.MethodPost:
		if state.RequestJoinLocked(id, caller) {
			changed = []string{id}
		}
		return done("POST /parties/v1/parties/{partyId}/request", party)
	case len(seg) >= 7 && seg[4] == "request" && seg[6] == "decline":
		if state.DeclineRequestLocked(id, seg[5]) {
			changed = []string{id}
		}
		return done("POST /parties/v1/parties/{partyId}/request/{id}/decline", party)
	case len(seg) >= 9 && seg[4] == "invites" && seg[5] == "name" && seg[7] == "tag":
		if to := profiles[strings.ToLower(seg[6]+"#"+seg[8])]; to != "" && state.InviteLocked(id, caller, to) {
			changed, notify = []string{id}, []string{to}
		}
		return done("POST /parties/v1/parties/{partyId}/invites", party)
	case len(seg) >= 7 && seg[4] == "invites" && seg[6] == "decline":
		if invitee := state.DeclineLocked(id, seg[5]); invitee != "" {
			changed, notify = []string{id}, []string{invitee}
		}
		return done("POST /parties/v1/parties/{partyId}/invites/{id}/decline", party)
	}

	// Run the single-party handlers below against this party only.
	view := &state.State{PUUID: caller, PartyID: id, PartyState: party, Region: region, Version: version}
	key, cat, ok := handlePartyView(view, w, r, p)
	if r.Method != http.MethodGet && !strings.HasSuffix(p, "/muctoken") {
		changed = []string{id}
	}
	return key, cat, ok
}
