package routes

import (
	"net/http"
	"slices"
	"strings"

	"nihon/backend/Valorant/state"
)

// partyAction handles /parties/v1/parties/{id}/... with PartiesMu held.
func (q *request) partyAction(seg []string, c *change) string {
	caller := q.a.PUUID
	id := seg[3]
	party := state.PartyByIDLocked(id)
	stale := party == nil
	if stale {
		// The client's view is old: answer with its own party and reload it.
		id, party = q.s.PartyOfLocked(caller)
		c.parties, c.players = []string{id}, []string{caller}
	}
	key := q.r.Method + " /parties/v1/parties/{partyId}"
	if len(seg) > 4 {
		key += "/" + seg[4]
	}
	switch {
	case len(seg) == 4: // read only
	case seg[4] == "muctoken":
		base, _ := state.Origin(q.r)
		q.send(map[string]any{"Token": q.a.AccessToken(base), "Room": id + "@ares-parties." + q.a.Region + "1.pvp.net"})
		return key
	case stale && (seg[4] == "request" || seg[4] == "invites"):
		// must not land on the caller's own party
	case q.invitation(seg, id, c):
	default:
		if q.partySetting(seg, party) {
			state.Bump(party)
		}
		if q.r.Method != http.MethodGet {
			c.parties = []string{id}
		}
	}
	q.send(party)
	return key
}

func (q *request) invitation(seg []string, id string, c *change) bool {
	caller := q.a.PUUID
	switch {
	case len(seg) == 5 && seg[4] == "request" && q.r.Method == http.MethodPost:
		body := Body(q.r)
		if requester, mutual := state.HasPendingRequestFromPartyLocked(caller, id); mutual {
			// Both sides have now requested to group up: merge into one party.
			if old, ok := q.s.JoinPartyLocked(caller, id); ok {
				c.parties, c.players = []string{old, id}, []string{caller, requester}
				break
			}
		}
		var subjects []string
		raw, _ := body["Subjects"].([]any)
		if len(raw) == 0 {
			raw, _ = body["subjects"].([]any)
		}
		for _, v := range raw {
			if s, ok := v.(string); ok && s != "" {
				subjects = append(subjects, s)
			}
		}
		if state.RequestJoinLocked(id, caller, subjects) {
			c.parties, c.players = []string{id}, []string{caller}
		}
	case len(seg) >= 7 && seg[4] == "request" && seg[6] == "accept":
		if requester := state.RequestRequesterLocked(id, seg[5]); requester != "" {
			if old, ok := q.s.JoinPartyLocked(requester, id); ok {
				c.parties, c.players = []string{old, id}, []string{requester}
			}
		}
	case len(seg) >= 7 && seg[4] == "request" && seg[6] == "decline":
		if requester := state.DeclineRequestLocked(id, seg[5]); requester != "" {
			c.parties, c.players = []string{id}, []string{requester}
		}
	case len(seg) >= 9 && seg[4] == "invites" && seg[5] == "name" && seg[7] == "tag":
		if to, ok := q.s.Find("", seg[6], seg[8]); ok && state.InviteLocked(id, caller, to.PUUID) {
			c.parties, c.players = []string{id}, []string{to.PUUID}
		}
	case len(seg) >= 7 && seg[4] == "invites" && seg[6] == "decline":
		if invitee := state.DeclineLocked(id, seg[5]); invitee != "" {
			c.parties, c.players = []string{id}, []string{invitee}
		}
	default:
		return false
	}
	return true
}

func transition(party map[string]any, to, reason string) {
	party["PreviousState"], party["State"], party["StateTransitionReason"] = party["State"], to, reason
}

// partySetting applies what the client asks, and reports whether it changed.
func (q *request) partySetting(seg []string, party map[string]any) bool {
	body := Body(q.r)
	path := strings.Join(seg[4:], "/")
	cgd, _ := party["CustomGameData"].(map[string]any)
	mm, _ := party["MatchmakingData"].(map[string]any)
	switch {
	case seg[4] == "customgamemembership" && len(seg) > 5:
		subject := Str(body, "Subject", "subject", "playerToPutOnTeam")
		if subject == "" {
			subject = q.a.PUUID
		}
		state.MoveToTeamLocked(party, subject, seg[5])
	case path == "startcustomgame":
		mapPath, modePath := "/Game/Maps/Ascent/Ascent", "/Game/GameModes/Bomb/BombGameMode.BombGameMode_C"
		if cgd != nil {
			if settings, ok := cgd["Settings"].(map[string]any); ok {
				if mp := Str(settings, "Map", "map"); mp != "" {
					mapPath = mp
				}
				if md := Str(settings, "Mode", "mode"); md != "" {
					modePath = md
				}
			}
		}
		members := state.PartyMembersLocked(Str(party, "ID"))
		if len(members) == 0 {
			members = []string{q.a.PUUID}
		}
		RequestGameserverStart(mapPath, modePath, "custom", members)
		transition(party, "STARTING_MATCH", "StartCustomGame")
	case path == "makecustomgame":
		transition(party, "CUSTOM_GAME_SETUP", "MakeCustomGame")
	case path == "makedefault":
		transition(party, "DEFAULT", "MakeDefault")
	case path == "queue" || path == "matchmaking/queue":
		if queue := Str(body, "queueID", "queueId", "QueueID", "QueueId"); queue != "" && mm != nil {
			mm["QueueID"] = queue
			list, _ := party["EligibleQueues"].([]any)
			if !slices.Contains(list, any(queue)) {
				party["EligibleQueues"] = append(list, queue)
			}
		}
		transition(party, "DEFAULT", "ChangeQueue")
	case path == "matchmaking/join":
		transition(party, "MATCHMAKING", "EnterMatchmaking")
		party["QueueEntryTime"] = now()
	case path == "matchmaking/leave":
		transition(party, "DEFAULT", "LeaveMatchmaking")
		party["QueueEntryTime"] = "0001-01-01T00:00:00Z"
	case path == "customgamesettings" && cgd != nil:
		settings, _ := cgd["Settings"].(map[string]any)
		if settings == nil {
			settings = map[string]any{}
			cgd["Settings"] = settings
		}
		canonical := map[string]string{
			"name":        "Name",
			"description": "Description",
			"map":         "Map",
			"mode":        "Mode",
			"gamepod":     "GamePod",
			"usebots":     "UseBots",
			"gamerules":   "GameRules",
		}
		for k, v := range body {
			key := k
			if ckey, ok := canonical[strings.ToLower(k)]; ok {
				key = ckey
				if key != k {
					delete(settings, k)
				}
			}
			if key == "GamePod" {
				if s, _ := v.(string); s == "" {
					continue
				}
			}
			settings[key] = v
		}
	case path == "accessibility" && Str(body, "accessibility", "Accessibility") != "":
		party["Accessibility"] = Str(body, "accessibility", "Accessibility")
	case seg[len(seg)-1] == "setReady":
		target := state.PathID(strings.Join(seg[4:], "/"))
		if target == "" {
			target = q.a.PUUID
		}
		ready, ok := body["ready"].(bool)
		for _, m := range state.Objects(party["Members"]) {
			if ok && m["Subject"] == target {
				m["IsReady"] = ready
			}
		}
		return ok
	default:
		return false
	}
	return true
}
