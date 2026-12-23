package routes

import (
	"encoding/json"
	"net/http"
	"strings"
	"time"

	"nihon/backend/Valorant/responses"
	"nihon/backend/Valorant/state"
)

var customMaps108 = []string{
	"/Game/Maps/Ascent/Ascent",
	"/Game/Maps/Bonsai/Bonsai",
	"/Game/Maps/Duality/Duality",
	"/Game/Maps/Triad/Triad",
	"/Game/Maps/Poveglia/Poveglia",
}

var customModes108 = []string{
	"/Game/GameModes/Bomb/BombGameMode.BombGameMode_C",
	"/Game/GameModes/QuickBomb/QuickBombGameMode.QuickBombGameMode_C",
	"/Game/GameModes/Deathmatch/DeathmatchGameMode.DeathmatchGameMode_C",
	"/Game/GameModes/ShootingRange/ShootingRangeGameMode.ShootingRangeGameMode_C",
}

func build108Queues() []map[string]any {
	maps108 := []string{
		"/Game/Maps/Ascent/Ascent:1",
		"/Game/Maps/Bonsai/Bonsai:1",
		"/Game/Maps/Duality/Duality:1",
		"/Game/Maps/Triad/Triad:1",
	}
	makeQueue := func(id, mode string, teamSize, numTeams, maxParty, minParty int, invalid []int, ranked bool, prio int) map[string]any {
		return map[string]any{
			"QueueID":                               id,
			"Enabled":                               true,
			"TeamSize":                              teamSize,
			"NumTeams":                              numTeams,
			"MaxPartySize":                          maxParty,
			"MinPartySize":                          minParty,
			"InvalidPartySizes":                     invalid,
			"MaxPartySizeHighSkill":                 maxParty,
			"HighSkillTier":                         21,
			"MaxSkillTier":                          0,
			"AllowFullPartyBypassSkillRestrictions": true,
			"ApplyRRPenaltyToFullParty":             false,
			"AllowFiveStackRestrictions":            false,
			"Mode":                                  mode,
			"IsRanked":                              ranked,
			"MinimumGamesRequired":                  0,
			"PartyMaxCompetitiveTierRange":          24,
			"FullPartyMaxCompetitiveTierRange":      24,
			"QueuesForMinimumGamesEligibility":      []string{},
			"IsTournament":                          false,
			"IsTournamentV2":                        false,
			"RequireRoster":                         false,
			"Priority":                              prio,
			"UseAccountLevelRequirement":            false,
			"MinimumAccountLevelRequired":           0,
			"GameRules":                             map[string]any{},
			"SupportedPlatformTypes":                []string{"PC"},
			"DisabledContent":                       []any{},
			"NextScheduleChangeSeconds":             0,
			"TimeUntilNextScheduleChangeSeconds":    0,
			"MapWeights":                            maps108,
		}
	}
	return []map[string]any{
		makeQueue("unrated", "/Game/GameModes/Bomb/BombGameMode.BombGameMode_C", 5, 2, 5, 1, []int{}, false, 1),
		makeQueue("competitive", "/Game/GameModes/Bomb/BombGameMode.BombGameMode_C", 5, 2, 5, 1, []int{}, true, 2),
		makeQueue("spikerush", "/Game/GameModes/QuickBomb/QuickBombGameMode.QuickBombGameMode_C", 5, 2, 5, 1, []int{}, false, 3),
		makeQueue("deathmatch", "/Game/GameModes/Deathmatch/DeathmatchGameMode.DeathmatchGameMode_C", 1, 10, 1, 1, []int{}, false, 4),
	}
}

func bumpPartyVersion(party map[string]any) {
	if party == nil {
		return
	}
	switch v := party["Version"].(type) {
	case int:
		party["Version"] = v + 1
	case float64:
		party["Version"] = int(v) + 1
	default:
		party["Version"] = 2
	}
}

func ensurePartyDefaults(s *state.State) {
	if s.PartyState == nil {
		return
	}
	if st, _ := s.PartyState["State"].(string); st == "" {
		s.PartyState["State"] = "DEFAULT"
	}
	s.PartyState["EligibleQueues"] = []string{"unrated", "competitive", "spikerush", "deathmatch"}
	if mm, ok := s.PartyState["MatchmakingData"].(map[string]any); ok {
		if qid, _ := mm["QueueID"].(string); qid == "" || qid == "v" {
			mm["QueueID"] = "unrated"
		}
		if _, hasPairs := mm["QueueIneligibleMemberPairs"]; !hasPairs {
			mm["QueueIneligibleMemberPairs"] = []any{}
		}
	} else {
		s.PartyState["MatchmakingData"] = map[string]any{
			"QueueID":                    "unrated",
			"QueueIneligibleMemberPairs": []any{},
			"PreferredGamePods":          []string{"aresriot.aws-rclusterprod-euc1-1.eu-gp-frankfurt-1"},
			"SkillDisparityRRPenalty":    0,
		}
	}
	cgd, ok := s.PartyState["CustomGameData"].(map[string]any)
	if !ok {
		cgd = map[string]any{}
		s.PartyState["CustomGameData"] = cgd
	}
	settings, ok := cgd["Settings"].(map[string]any)
	if !ok {
		settings = map[string]any{}
		cgd["Settings"] = settings
	}
	if m, _ := settings["Map"].(string); m == "" {
		settings["Map"] = customMaps108[0]
	}
	if mode, _ := settings["Mode"].(string); mode == "" {
		settings["Mode"] = customModes108[0]
	}
	if _, ok := settings["GamePod"].(string); !ok || settings["GamePod"] == "" {
		settings["GamePod"] = "aresriot.aws-rclusterprod-euc1-1.eu-gp-frankfurt-1"
	}
	if _, ok := settings["GameRules"]; !ok {
		settings["GameRules"] = map[string]any{
			"AllowGameModifiers": "true",
			"IsOvertimeWinByTwo": "true",
			"PlayOutAllRounds":   "false",
			"SkipMatchHistory":   "false",
			"TournamentMode":     "false",
		}
	}
	membership, ok := cgd["Membership"].(map[string]any)
	if !ok {
		membership = map[string]any{}
		cgd["Membership"] = membership
	}
	for _, key := range []string{"teamOne", "teamTwo", "teamSpectate", "teamOneCoaches", "teamTwoCoaches"} {
		if membership[key] == nil {
			membership[key] = []any{}
		}
	}
}

func toMemberSlice(v any) []map[string]any {
	switch list := v.(type) {
	case []map[string]any:
		return list
	case []any:
		out := make([]map[string]any, 0, len(list))
		for _, elem := range list {
			if m, ok := elem.(map[string]any); ok {
				out = append(out, m)
			}
		}
		return out
	default:
		return nil
	}
}

func moveSubjectToTeam(party map[string]any, subject, targetTeam string) {
	if party == nil || subject == "" {
		return
	}
	cgd, ok := party["CustomGameData"].(map[string]any)
	if !ok {
		return
	}
	membership, ok := cgd["Membership"].(map[string]any)
	if !ok {
		return
	}
	teams := []string{"teamOne", "teamTwo", "teamSpectate", "teamOneCoaches", "teamTwoCoaches"}
	normalized := map[string]string{
		"teamone":        "teamOne",
		"teamtwo":        "teamTwo",
		"teamspectate":   "teamSpectate",
		"teamonecoaches": "teamOneCoaches",
		"teamtwocoaches": "teamTwoCoaches",
	}
	dest := normalized[strings.ToLower(strings.TrimSpace(targetTeam))]
	if dest == "" {
		dest = "teamOne"
	}

	for _, t := range teams {
		list := toMemberSlice(membership[t])
		filtered := make([]map[string]any, 0, len(list))
		for _, item := range list {
			if sub, _ := item["Subject"].(string); sub != subject {
				filtered = append(filtered, item)
			}
		}
		if t == dest {
			filtered = append(filtered, map[string]any{"Subject": subject})
		}
		membership[t] = filtered
	}
}

func handlePartyView(s *state.State, w http.ResponseWriter, r *http.Request, p string) (string, string, bool) {
	switch {
	case p == "/matchmaking/v1/queues/configs", strings.HasPrefix(p, "/matchmaking/v1/queues/"):
		queues := build108Queues()
		state.WriteJSON(w, http.StatusOK, map[string]any{
			"EnabledQueues": queues,
			"Queues":        queues,
		})
		return "GET /matchmaking/v1/queues/configs", "Valorant GLZ", true

	case p == "/parties/v1/parties/customgameconfigs":
		queues := build108Queues()
		state.WriteJSON(w, http.StatusOK, map[string]any{
			"Enabled":       true,
			"EnabledMaps":   customMaps108,
			"EnabledModes":  customModes108,
			"EnabledQueues": queues,
			"Queues":        queues,
			"GamePodPingServiceInfo": map[string]any{
				"aresriot.aws-rclusterprod-euc1-1.eu-gp-frankfurt-1": map[string]any{
					"SecurityHash":       123456789,
					"ObfuscatedIP":       2130706433,
					"PingProxyAddress":   "127.0.0.1",
					"PingProxyAddresses": []string{"127.0.0.1"},
				},
			},
		})
		return "GET /parties/v1/parties/customgameconfigs", "Valorant GLZ", true

	case strings.HasPrefix(p, "/parties/v1/parties/") && strings.HasSuffix(p, "/muctoken"):
		s.Mu.RLock()
		partyID := s.PartyID
		s.Mu.RUnlock()
		state.WriteJSON(w, http.StatusOK, map[string]any{
			"Token": s.AccessToken(),
			"Room":  partyID + "@ares-parties.eu1.pvp.net",
		})
		return "GET /parties/v1/parties/{partyId}/muctoken", "Valorant GLZ", true

	case strings.HasPrefix(p, "/parties/v1/parties/") && strings.Contains(p, "/customgamemembership/"):
		idx := strings.Index(p, "/customgamemembership/")
		team := strings.Trim(p[idx+len("/customgamemembership/"):], "/")
		var body map[string]any
		_ = json.NewDecoder(r.Body).Decode(&body)
		subject, _ := body["Subject"].(string)
		if subject == "" {
			subject, _ = body["subject"].(string)
		}
		s.Mu.Lock()
		ensurePartyDefaults(s)
		if subject == "" {
			subject = s.PUUID
		}
		moveSubjectToTeam(s.PartyState, subject, team)
		bumpPartyVersion(s.PartyState)
		party := s.PartyState
		s.Mu.Unlock()
		state.WriteJSON(w, http.StatusOK, party)
		return "POST /parties/v1/parties/{partyId}/customgamemembership/{team}", "Valorant GLZ", true

	case strings.HasPrefix(p, "/parties/v1/parties/") && strings.HasSuffix(p, "/makecustomgame"):
		s.Mu.Lock()
		ensurePartyDefaults(s)
		if s.PartyState != nil {
			s.PartyState["PreviousState"] = s.PartyState["State"]
			s.PartyState["State"] = "CUSTOM_GAME_SETUP"
			s.PartyState["StateTransitionReason"] = "MakeCustomGame"
			bumpPartyVersion(s.PartyState)
		}
		party := s.PartyState
		s.Mu.Unlock()
		state.WriteJSON(w, http.StatusOK, party)
		return "POST /parties/v1/parties/{partyId}/makecustomgame", "Valorant GLZ", true

	case strings.HasPrefix(p, "/parties/v1/parties/") && strings.HasSuffix(p, "/makedefault"):
		s.Mu.Lock()
		ensurePartyDefaults(s)
		if s.PartyState != nil {
			s.PartyState["PreviousState"] = s.PartyState["State"]
			s.PartyState["State"] = "DEFAULT"
			s.PartyState["StateTransitionReason"] = "MakeDefault"
			bumpPartyVersion(s.PartyState)
		}
		party := s.PartyState
		s.Mu.Unlock()
		state.WriteJSON(w, http.StatusOK, party)
		return "POST /parties/v1/parties/{partyId}/makedefault", "Valorant GLZ", true

	case strings.HasPrefix(p, "/parties/v1/parties/") && (strings.HasSuffix(p, "/queue") || strings.HasSuffix(p, "/matchmaking/queue")):
		var body map[string]any
		_ = json.NewDecoder(r.Body).Decode(&body)
		qid := ""
		for _, k := range []string{"queueID", "queueId", "QueueID", "QueueId"} {
			if v, ok := body[k].(string); ok && v != "" {
				qid = v
				break
			}
		}
		s.Mu.Lock()
		ensurePartyDefaults(s)
		if qid != "" {
			if mm, ok := s.PartyState["MatchmakingData"].(map[string]any); ok {
				mm["QueueID"] = qid
			}
		}
		if s.PartyState != nil {
			s.PartyState["PreviousState"] = s.PartyState["State"]
			s.PartyState["State"] = "DEFAULT"
			s.PartyState["StateTransitionReason"] = "ChangeQueue"
			bumpPartyVersion(s.PartyState)
		}
		party := s.PartyState
		s.Mu.Unlock()
		state.WriteJSON(w, http.StatusOK, party)
		return "POST /parties/v1/parties/{partyId}/queue", "Valorant GLZ", true

	case strings.HasPrefix(p, "/parties/v1/parties/") && strings.HasSuffix(p, "/matchmaking/join"):
		s.Mu.Lock()
		ensurePartyDefaults(s)
		if s.PartyState != nil {
			s.PartyState["PreviousState"] = s.PartyState["State"]
			s.PartyState["State"] = "MATCHMAKING"
			s.PartyState["StateTransitionReason"] = "EnterMatchmaking"
			s.PartyState["QueueEntryTime"] = time.Now().UTC().Format(time.RFC3339)
			bumpPartyVersion(s.PartyState)
		}
		party := s.PartyState
		s.Mu.Unlock()
		state.WriteJSON(w, http.StatusOK, party)
		return "POST /parties/v1/parties/{partyId}/matchmaking/join", "Valorant GLZ", true

	case strings.HasPrefix(p, "/parties/v1/parties/") && strings.HasSuffix(p, "/matchmaking/leave"):
		s.Mu.Lock()
		ensurePartyDefaults(s)
		if s.PartyState != nil {
			s.PartyState["PreviousState"] = s.PartyState["State"]
			s.PartyState["State"] = "DEFAULT"
			s.PartyState["StateTransitionReason"] = "LeaveMatchmaking"
			s.PartyState["QueueEntryTime"] = "0001-01-01T00:00:00Z"
			bumpPartyVersion(s.PartyState)
		}
		party := s.PartyState
		s.Mu.Unlock()
		state.WriteJSON(w, http.StatusOK, party)
		return "POST /parties/v1/parties/{partyId}/matchmaking/leave", "Valorant GLZ", true

	case strings.HasPrefix(p, "/parties/v1/parties/") && strings.HasSuffix(p, "/customgamesettings"):
		var body map[string]any
		_ = json.NewDecoder(r.Body).Decode(&body)
		s.Mu.Lock()
		ensurePartyDefaults(s)
		if s.PartyState != nil && body != nil {
			if cgd, ok := s.PartyState["CustomGameData"].(map[string]any); ok {
				settings, _ := cgd["Settings"].(map[string]any)
				if settings == nil {
					settings = map[string]any{}
				}
				for k, v := range body {
					settings[k] = v
				}
				cgd["Settings"] = settings
			}
			bumpPartyVersion(s.PartyState)
		}
		party := s.PartyState
		s.Mu.Unlock()
		state.WriteJSON(w, http.StatusOK, party)
		return "POST /parties/v1/parties/{partyId}/customgamesettings", "Valorant GLZ", true

	case strings.HasPrefix(p, "/parties/v1/parties/") && strings.HasSuffix(p, "/accessibility"):
		var body map[string]any
		_ = json.NewDecoder(r.Body).Decode(&body)
		s.Mu.Lock()
		ensurePartyDefaults(s)
		if acc, ok := body["accessibility"].(string); ok && acc != "" && s.PartyState != nil {
			s.PartyState["Accessibility"] = acc
			bumpPartyVersion(s.PartyState)
		}
		party := s.PartyState
		s.Mu.Unlock()
		state.WriteJSON(w, http.StatusOK, party)
		return "POST /parties/v1/parties/{partyId}/accessibility", "Valorant GLZ", true

	case strings.HasPrefix(p, "/parties/v1/parties/") && strings.HasSuffix(p, "/setReady"):
		var body map[string]any
		_ = json.NewDecoder(r.Body).Decode(&body)
		s.Mu.Lock()
		ensurePartyDefaults(s)
		if ready, ok := body["ready"].(bool); ok {
			if members, ok := s.PartyState["Members"].([]map[string]any); ok && len(members) > 0 {
				for _, m := range members {
					if m["Subject"] == s.PUUID {
						m["IsReady"] = ready
					}
				}
			}
			bumpPartyVersion(s.PartyState)
		}
		party := s.PartyState
		s.Mu.Unlock()
		state.WriteJSON(w, http.StatusOK, party)
		return "POST /parties/v1/parties/{partyId}/members/{puuid}/setReady", "Valorant GLZ", true

	case strings.HasPrefix(p, "/parties/v1/parties/"):
		s.Mu.Lock()
		ensurePartyDefaults(s)
		party := s.PartyState
		s.Mu.Unlock()
		state.WriteJSON(w, http.StatusOK, party)
		return "GET /parties/v1/parties/{partyId}", "Valorant GLZ", true

	case strings.HasPrefix(p, "/pregame/v1/players/"), strings.HasPrefix(p, "/core-game/v1/players/"):
		responses.Write(w, http.StatusNotFound, "not_in_match.json", nil)
		return "GET " + p, "Valorant GLZ", true
	}
	return "", "", false
}