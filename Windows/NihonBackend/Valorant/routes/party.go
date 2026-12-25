package routes

import (
	"net/http"
	"strings"

	"nihon/backend/Valorant/state"
)

// OnPartyChange is told which players need to reload which parties.
var OnPartyChange = func(partyIDs, puuids []string) {}

// change collects what has to be pushed to the game windows.
type change struct{ parties, players []string }

func handleParty(q *request) (string, string, bool) {
	switch {
	case q.p == "/parties/v1/parties/customgameconfigs":
		q.customConfigs()
		return "GET " + q.p, "Valorant GLZ", true
	case strings.HasPrefix(q.p, "/matchmaking/v1/queues/"):
		q.queueConfigs()
		return "GET /matchmaking/v1/queues/configs", "Valorant GLZ", true
	}
	seg := strings.Split(strings.Trim(q.p, "/"), "/") // parties v1 players|parties id ...
	if len(seg) < 4 || seg[0] != "parties" || (seg[2] != "players" && seg[2] != "parties") {
		return "", "", false
	}
	var c change
	state.PartiesMu.Lock()
	var key string
	if seg[2] == "players" {
		key = q.partyPlayer(seg, &c)
	} else {
		key = q.partyAction(seg, &c)
	}
	for _, id := range c.parties {
		c.players = append(c.players, state.PartyMembersLocked(id)...)
	}
	state.PartiesMu.Unlock()
	if len(c.parties) > 0 {
		OnPartyChange(c.parties, c.players)
	}
	return key, "Valorant GLZ", true
}

func (q *request) partyPlayer(seg []string, c *change) string {
	target := seg[3]
	switch {
	case len(seg) >= 6 && seg[4] == "joinparty":
		if old, ok := q.s.JoinPartyLocked(target, seg[5]); ok {
			c.parties, c.players = []string{old, seg[5]}, []string{target}
		}
	case q.r.Method == http.MethodDelete: // leave, or kick
		old := state.LeavePartyLocked(target)
		id, _ := q.s.PartyOfLocked(target)
		c.parties, c.players = []string{old, id}, []string{target}
	}
	id, _ := q.s.PartyOfLocked(target)
	q.send(map[string]any{
		"Subject": target, "Version": state.PlayerVersionLocked(target), "CurrentPartyID": id,
		"Invites": state.InvitesForLocked(target), "Requests": state.RequestsForLocked(target),
		"PlatformInfo": q.s.Get(target).Platform,
	})
	return q.r.Method + " /parties/v1/players/{puuid}"
}
