package routes

import (
	"encoding/json"
	"strings"
	"sync"
	"time"

	"nihon/backend/Valorant/state"
)

type gsRegistration struct {
	Host          string `json:"host"`
	Port          int    `json:"port"`
	Map           string `json:"map"`
	Mode          string `json:"mode"`
	Listening     bool   `json:"listening"`
	Players       int    `json:"players"`
	Phase         string `json:"phase"`
	Round         int    `json:"round"`
	LastHeartbeat int64  `json:"lastHeartbeat"`
}

type gsStartCmd struct {
	Pending bool   `json:"pending"`
	Map     string `json:"map"`
	Mode    string `json:"mode"`
}

type valMatchPlayer struct {
	Subject      string `json:"Subject"`
	CharacterID  string `json:"CharacterID"`
	Locked       bool   `json:"Locked"`
	TeamID       string `json:"TeamID"`
}

type valActiveMatch struct {
	ID       string                     `json:"id"`
	MapID    string                     `json:"mapId"`
	ModeID   string                     `json:"modeId"`
	QueueID  string                     `json:"queueId"`
	State    string                     `json:"state"` // "pregame" | "coregame"
	Version  int                        `json:"version"`
	Players  map[string]*valMatchPlayer `json:"players"`
	Created  time.Time                  `json:"created"`
}

const nihonCoreMatchID = "88a1b12a-52ac-42b6-b443-a59bee67977e"

var (
	OnMatchChange func(matchID, matchState, region string, players []string)

	gsMu        sync.Mutex
	gsInfo      = gsRegistration{Host: "127.0.0.1", Port: 7777, Map: "/Game/Maps/Ascent/Ascent", Mode: "/Game/GameModes/Bomb/BombGameMode.BombGameMode_C"}
	gsPending   gsStartCmd
	matchByID   = map[string]*valActiveMatch{}
	matchByUser = map[string]*valActiveMatch{}
)

// ActiveMatchPlayers returns the PUUIDs in the active match (or nil if none).
func ActiveMatchPlayers(matchID string) []string {
	gsMu.Lock()
	defer gsMu.Unlock()
	m := matchByID[matchID]
	if m == nil {
		m = matchByID[nihonCoreMatchID]
	}
	if m == nil {
		return nil
	}
	out := make([]string, 0, len(m.Players))
	for id := range m.Players {
		out = append(out, id)
	}
	return out
}

// RequestGameserverStart queues a map/mode launch for the registered Valorant gameserver
// and creates an active pregame match for the party members.
func RequestGameserverStart(mapPath, modePath, queueID string, members []string) string {
	gsMu.Lock()

	if mapPath == "" {
		mapPath = "/Game/Maps/Ascent/Ascent"
	}
	if modePath == "" {
		modePath = "/Game/GameModes/Bomb/BombGameMode.BombGameMode_C"
	}
	if queueID == "" {
		queueID = "custom"
	}

	if !gsInfo.Listening || (gsInfo.Map != "" && !strings.EqualFold(gsInfo.Map, mapPath)) {
		gsPending = gsStartCmd{Pending: true, Map: mapPath, Mode: modePath}
	}

	matchID := nihonCoreMatchID
	m := &valActiveMatch{
		ID:      matchID,
		MapID:   mapPath,
		ModeID:  modePath,
		QueueID: queueID,
		State:   "pregame",
		Version: 1,
		Players: map[string]*valMatchPlayer{},
		Created: time.Now(),
	}
	for i, puuid := range members {
		team := "Blue"
		if i%2 == 1 {
			team = "Red"
		}
		m.Players[puuid] = &valMatchPlayer{Subject: puuid, TeamID: team}
		matchByUser[puuid] = m
	}
	matchByID[matchID] = m
	cb := OnMatchChange
	gsMu.Unlock()

	if cb != nil {
		cb(matchID, "pregame", state.Defaults().Region, members)
	}
	return matchID
}

func handleGameserver(q *request) (string, string, bool) {
	p := q.p
	switch {
	case p == "/nihon/gs/register":
		body := Body(q.r)
		gsMu.Lock()
		if h := Str(body, "host", "Host"); h != "" {
			gsInfo.Host = h
		}
		if portVal, ok := body["port"].(float64); ok && portVal > 0 {
			gsInfo.Port = int(portVal)
		}
		if m := Str(body, "map", "Map"); m != "" {
			gsInfo.Map = m
		}
		if mode := Str(body, "mode", "Mode"); mode != "" {
			gsInfo.Mode = mode
		}
		if l, ok := body["listening"].(bool); ok {
			gsInfo.Listening = l
		}
		if pl, ok := body["players"].(float64); ok {
			gsInfo.Players = int(pl)
		}
		if ph := Str(body, "phase", "Phase"); ph != "" {
			gsInfo.Phase = ph
		}
		if rd, ok := body["round"].(float64); ok {
			gsInfo.Round = int(rd)
		}
		gsInfo.LastHeartbeat = time.Now().Unix()

		cmd := gsPending
		if gsPending.Pending {
			gsPending.Pending = false
		}
		gsMu.Unlock()

		activeAcc := q.s.Get(q.s.Active())
		q.send(map[string]any{
			"ok":           true,
			"startPending": cmd.Pending,
			"map":          cmd.Map,
			"mode":         cmd.Mode,
			"activeName":   activeAcc.GameName,
			"activeTag":    activeAcc.TagLine,
			"activePuuid":  activeAcc.PUUID,
		})
		return "POST /nihon/gs/register", "Valorant GS", true

	case p == "/nihon/gs/me":
		q.send(map[string]any{
			"puuid": q.a.PUUID,
			"name":  q.a.GameName,
			"tag":   q.a.TagLine,
		})
		return "GET /nihon/gs/me", "Valorant GS", true

	case p == "/nihon/gs/status":
		gsMu.Lock()
		info := gsInfo
		pending := gsPending
		gsMu.Unlock()
		q.send(map[string]any{"gameserver": info, "pending": pending})
		return "GET /nihon/gs/status", "Valorant GS", true

	case p == "/nihon/gs/start":
		body := Body(q.r)
		mapPath := Str(body, "map", "Map")
		modePath := Str(body, "mode", "Mode")
		if mapPath == "" {
			mapPath = "/Game/Maps/Ascent/Ascent"
		}
		if modePath == "" {
			modePath = "/Game/GameModes/Bomb/BombGameMode.BombGameMode_C"
		}
		state.PartiesMu.Lock()
		_, party := q.s.PartyOfLocked(q.a.PUUID)
		members := state.PartyMembersLocked(Str(party, "ID"))
		state.PartiesMu.Unlock()
		if len(members) == 0 {
			members = []string{q.a.PUUID}
		}

		gsMu.Lock()
		if !gsInfo.Listening {
			gsPending = gsStartCmd{Pending: true, Map: mapPath, Mode: modePath}
		}
		m := matchByID[nihonCoreMatchID]
		if m == nil {
			m = &valActiveMatch{
				ID:      nihonCoreMatchID,
				MapID:   mapPath,
				ModeID:  modePath,
				QueueID: "custom",
				State:   "coregame",
				Version: 1,
				Players: map[string]*valMatchPlayer{},
				Created: time.Now(),
			}
			matchByID[nihonCoreMatchID] = m
		} else {
			m.MapID = mapPath
			m.ModeID = modePath
			m.State = "coregame"
			m.Version++
		}
		for _, pid := range members {
			if m.Players[pid] == nil {
				m.Players[pid] = &valMatchPlayer{Subject: pid, TeamID: "Blue", Locked: true}
			}
			matchByUser[pid] = m
		}
		if m.Players[q.a.PUUID] == nil {
			m.Players[q.a.PUUID] = &valMatchPlayer{Subject: q.a.PUUID, TeamID: "Blue", Locked: true}
		}
		matchByUser[q.a.PUUID] = m
		playerIDs := make([]string, 0, len(m.Players))
		for pid := range m.Players {
			playerIDs = append(playerIDs, pid)
		}
		info := gsInfo
		cb := OnMatchChange
		gsMu.Unlock()

		if cb != nil {
			cb(m.ID, "coregame", q.a.Region, playerIDs)
		}
		q.send(map[string]any{
			"ok":        true,
			"host":      info.Host,
			"port":      info.Port,
			"listening": info.Listening,
			"matchId":   m.ID,
			"name":      q.a.GameName,
			"tag":       q.a.TagLine,
			"puuid":     q.a.PUUID,
		})
		return "POST /nihon/gs/start", "Valorant GS", true

	case strings.HasPrefix(p, "/pregame/v1/"):
		return handlePregame(q)

	case strings.HasPrefix(p, "/core-game/v1/"):
		return handleCoregame(q)
	}
	return "", "", false
}

func handlePregame(q *request) (string, string, bool) {
	seg := strings.Split(strings.Trim(q.p, "/"), "/")
	if len(seg) < 4 {
		return "", "", false
	}
	gsMu.Lock()
	defer gsMu.Unlock()

	if seg[2] == "players" {
		puuid := seg[3]
		m := matchByUser[puuid]
		if m == nil || m.State != "pregame" {
			return "", "", false // fall through to 404 not-in-match.json
		}
		q.send(map[string]any{"Subject": puuid, "MatchID": m.ID, "Version": m.Version})
		return "GET /pregame/v1/players/{puuid}", "Valorant Pregame", true
	}

	if seg[2] == "matches" {
		matchID := seg[3]
		m := matchByID[matchID]
		if m == nil {
			return "", "", false
		}
		if len(seg) >= 6 && (seg[4] == "select" || seg[4] == "lock") {
			agentID := seg[5]
			pl := m.Players[q.a.PUUID]
			if pl == nil {
				pl = &valMatchPlayer{Subject: q.a.PUUID, TeamID: "Blue"}
				m.Players[q.a.PUUID] = pl
				matchByUser[q.a.PUUID] = m
			}
			pl.CharacterID = agentID
			if seg[4] == "lock" {
				pl.Locked = true
			}
			m.Version++
			allLocked := len(m.Players) > 0
			for _, p := range m.Players {
				if !p.Locked {
					allLocked = false
					break
				}
			}
			if allLocked {
				m.State = "coregame"
			}
		}
		q.send(buildPregameMatchJSON(q.s, m))
		return q.r.Method + " /pregame/v1/matches/{matchId}", "Valorant Pregame", true
	}
	return "", "", false
}

func handleCoregame(q *request) (string, string, bool) {
	seg := strings.Split(strings.Trim(q.p, "/"), "/")
	if len(seg) < 4 {
		return "", "", false
	}
	gsMu.Lock()
	defer gsMu.Unlock()

	if seg[2] == "players" {
		puuid := seg[3]
		m := matchByUser[puuid]
		if m == nil || m.State != "coregame" {
			return "", "", false
		}
		q.send(map[string]any{"Subject": puuid, "MatchID": m.ID, "Version": m.Version})
		return "GET /core-game/v1/players/{puuid}", "Valorant CoreGame", true
	}

	if seg[2] == "matches" {
		matchID := seg[3]
		m := matchByID[matchID]
		if m == nil {
			return "", "", false
		}
		if len(seg) >= 5 && seg[4] == "loadouts" {
			loadouts := []map[string]any{}
			for _, pl := range m.Players {
				acc := q.s.Get(pl.Subject)
				loadouts = append(loadouts, map[string]any{
					"CharacterID": pl.CharacterID,
					"Loadout":     acc.Loadout,
				})
			}
			q.send(map[string]any{"Loadouts": loadouts})
			return "GET /core-game/v1/matches/{matchId}/loadouts", "Valorant CoreGame", true
		}
		q.send(buildCoregameMatchJSON(q.s, m, gsInfo))
		return "GET /core-game/v1/matches/{matchId}", "Valorant CoreGame", true
	}
	return "", "", false
}

func identityField(acc state.Account, key, fallback string) string {
	if id, ok := acc.Loadout["Identity"].(map[string]any); ok {
		if s, ok := id[key].(string); ok && s != "" {
			return s
		}
	}
	return fallback
}

func buildPregameMatchJSON(s *state.State, m *valActiveMatch) map[string]any {
	bluePlayers := []map[string]any{}
	for _, pl := range m.Players {
		acc := s.Get(pl.Subject)
		selState := ""
		if pl.Locked {
			selState = "locked"
		} else if pl.CharacterID != "" {
			selState = "selected"
		}
		bluePlayers = append(bluePlayers, map[string]any{
			"Subject":                pl.Subject,
			"CharacterID":            pl.CharacterID,
			"CharacterSelectionState": selState,
			"PregamePlayerState":     "joined",
			"CompetitiveTier":        27,
			"PlayerIdentity": map[string]any{
				"Subject":                pl.Subject,
				"PlayerCardID":           identityField(acc, "PlayerCardID", "9fb348bc-41a0-91ad-8a3e-818035c4e561"),
				"PlayerTitleID":          identityField(acc, "PlayerTitleID", "d13e579c-435e-44d4-cec2-6eae5a3c5ed4"),
				"AccountLevel":           100,
				"PreferredLevelBorderID": "00000000-0000-0000-0000-000000000000",
				"Incognito":              false,
				"HideAccountLevel":       false,
			},
		})
	}
	team := map[string]any{"TeamID": "Blue", "Players": bluePlayers}
	return map[string]any{
		"ID":                       m.ID,
		"Version":                  m.Version,
		"Teams":                    []any{team},
		"AllyTeam":                 team,
		"EnemyTeam":                nil,
		"ObserverSubjects":         []any{},
		"MatchCoaches":             []any{},
		"EnemyTeamSize":            5,
		"EnemyTeamLockCount":       0,
		"PregameState":             "character_select_active",
		"LastUpdated":              time.Now().UTC().Format(time.RFC3339),
		"MapID":                    m.MapID,
		"MapSelectPool":            []any{},
		"BannedMapIDs":             []any{},
		"ProvisioningFlowID":       "CustomGame",
		"IsRanked":                 false,
		"PhaseTimeRemainingNS":     int64(60) * 1e9,
		"StepTimeRemainingNS":      int64(60) * 1e9,
		"Mode":                     m.ModeID,
		"QueueID":                  m.QueueID,
	}
}

func buildCoregameMatchJSON(s *state.State, m *valActiveMatch, gs gsRegistration) map[string]any {
	players := []map[string]any{}
	for _, pl := range m.Players {
		acc := s.Get(pl.Subject)
		players = append(players, map[string]any{
			"Subject":     pl.Subject,
			"TeamID":      pl.TeamID,
			"CharacterID": pl.CharacterID,
			"PlayerIdentity": map[string]any{
				"Subject":                pl.Subject,
				"PlayerCardID":           identityField(acc, "PlayerCardID", "9fb348bc-41a0-91ad-8a3e-818035c4e561"),
				"PlayerTitleID":          identityField(acc, "PlayerTitleID", "d13e579c-435e-44d4-cec2-6eae5a3c5ed4"),
				"AccountLevel":           100,
				"PreferredLevelBorderID": "00000000-0000-0000-0000-000000000000",
				"Incognito":              false,
				"HideAccountLevel":       false,
			},
			"IsCoach": false,
		})
	}
	raw, _ := json.Marshal(map[string]any{
		"MatchID":            m.ID,
		"Version":            m.Version,
		"State":              "IN_PROGRESS",
		"MapID":              m.MapID,
		"ModeID":             m.ModeID,
		"ProvisioningFlow":   "CustomGame",
		"GamePodID":          "aresriot.aws-rclusterprod-euc1-1.eu-gp-frankfurt-1",
		"AllMUCName":         m.ID + "@ares-coregame.eu1.pvp.net",
		"TeamMUCName":        m.ID + "-blue@ares-coregame.eu1.pvp.net",
		"TeamVoiceID":        m.ID,
		"IsReconnectable":    true,
		"ConnectionDetails": map[string]any{
			"GameServerHosts":     []string{gs.Host},
			"GameServerHost":      gs.Host,
			"GameServerPort":      gs.Port,
			"GameServerObfuscatedIP": 0,
			"GameClientHash":      0,
			"PlayerKey":           "",
		},
		"Players": players,
	})
	var out map[string]any
	_ = json.Unmarshal(raw, &out)
	return out
}
