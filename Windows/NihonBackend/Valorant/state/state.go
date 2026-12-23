package state

import (
	"encoding/base64"
	"encoding/json"
	"net/http"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"sync"
	"time"
)

type EndpointDef struct {
	Method      string
	Path        string
	Service     string
	Description string
}

type AccountProfile struct {
	PUUID                 string              `json:"puuid"`
	GameName              string              `json:"gameName"`
	TagLine               string              `json:"tagLine"`
	Loadout               map[string]any      `json:"loadout"`
	OwnedItems            map[string][]string `json:"ownedItems"`
	ActiveSpecialContract string              `json:"activeSpecialContract"`
	VP                    int                 `json:"vp"`
	Radianite             int                 `json:"radianite"`
	KingdomCredits        int                 `json:"kingdomCredits"`
}

type State struct {
	Mu                    sync.RWMutex
	PUUID                 string
	GameName              string
	TagLine               string
	Region                string
	Shard                 string
	Locale                string
	PartyID               string
	Version               string
	Loadout               map[string]any
	PartyState            map[string]any
	Preferences           map[string]map[string]any
	OwnedItems            map[string][]string
	Profiles              map[string]*AccountProfile
	ActiveSpecialContract string
	UnlockAll             bool
	VP                    int
	Radianite             int
	KingdomCredits        int
	AccountLevel          int
	AccountXP             int
}

type persistedState struct {
	PUUID                 string                    `json:"puuid"`
	GameName              string                    `json:"gameName"`
	TagLine               string                    `json:"tagLine"`
	Version               string                    `json:"version,omitempty"`
	Loadout               map[string]any            `json:"loadout"`
	Preferences           map[string]map[string]any `json:"preferences"`
	OwnedItems            map[string][]string       `json:"ownedItems"`
	Profiles              map[string]*AccountProfile `json:"profiles,omitempty"`
	ActiveSpecialContract string                    `json:"activeSpecialContract"`
	UnlockAll             bool                      `json:"unlockAll"`
	VP                    int                       `json:"vp"`
	Radianite             int                       `json:"radianite"`
	KingdomCredits        int                       `json:"kingdomCredits"`
}

func stateFilePath() string {
	base := os.Getenv("LOCALAPPDATA")
	if base == "" {
		base = os.TempDir()
	}
	return filepath.Join(base, "Nihon", "valorant_state.json")
}

func cloneMap(src map[string]any) map[string]any {
	if src == nil {
		return nil
	}
	raw, err := json.Marshal(src)
	if err != nil {
		return map[string]any{}
	}
	var dst map[string]any
	if json.Unmarshal(raw, &dst) != nil {
		return map[string]any{}
	}
	return dst
}

func cloneOwnedItems(src map[string][]string) map[string][]string {
	dst := make(map[string][]string, len(src))
	for k, v := range src {
		cp := make([]string, len(v))
		copy(cp, v)
		dst[k] = cp
	}
	return dst
}

func NewState() *State {
	puuid := "f364fe90-de87-5962-bfcd-e1babb170e0a"
	partyID := "11111111-2222-3333-4444-555555555555"
	s := &State{
		PUUID:                 puuid,
		GameName:              "Nihon",
		TagLine:               "0001",
		Region:                "eu",
		Shard:                 "eu",
		Locale:                "fr_FR",
		PartyID:               partyID,
		Version:               "release-01.08-10-471230",
		Preferences:           map[string]map[string]any{},
		OwnedItems:            map[string][]string{},
		Profiles:              map[string]*AccountProfile{},
		ActiveSpecialContract: "00000000-0000-0000-0000-000000000000",
		UnlockAll:             true,
		VP:                    100000,
		Radianite:             1000,
		KingdomCredits:        10000,
		AccountLevel:          100,
		AccountXP:             2500,
	}
	s.Loadout = defaultLoadout(puuid)
	s.PartyState = defaultParty(partyID, puuid, s.Version)
	s.Profiles[puuid] = s.snapshotProfileLocked()
	s.Load()
	return s
}

func (s *State) snapshotProfileLocked() *AccountProfile {
	lo := cloneMap(s.Loadout)
	if lo == nil {
		lo = defaultLoadout(s.PUUID)
	}
	lo["Subject"] = s.PUUID
	return &AccountProfile{
		PUUID:                 s.PUUID,
		GameName:              s.GameName,
		TagLine:               s.TagLine,
		Loadout:               lo,
		OwnedItems:            cloneOwnedItems(s.OwnedItems),
		ActiveSpecialContract: s.ActiveSpecialContract,
		VP:                    s.VP,
		Radianite:             s.Radianite,
		KingdomCredits:        s.KingdomCredits,
	}
}

func (s *State) Load() {
	raw, err := os.ReadFile(stateFilePath())
	if err != nil {
		return
	}
	var ps persistedState
	if json.Unmarshal(raw, &ps) != nil {
		return
	}
	s.Mu.Lock()
	defer s.Mu.Unlock()
	if ps.Profiles != nil {
		s.Profiles = ps.Profiles
	}
	if ps.PUUID != "" {
		s.PUUID = ps.PUUID
	}
	if ps.GameName != "" {
		s.GameName = ps.GameName
	}
	if ps.TagLine != "" {
		s.TagLine = ps.TagLine
	}
	if ps.Version != "" {
		s.Version = ps.Version
	}
	if ps.Loadout != nil {
		s.Loadout = ps.Loadout
		s.Loadout["Subject"] = s.PUUID
		if _, hasLower := s.Loadout["subject"]; hasLower {
			s.Loadout["subject"] = s.PUUID
		}
	}
	if ps.Preferences != nil {
		s.Preferences = ps.Preferences
	}
	if ps.OwnedItems != nil {
		s.OwnedItems = ps.OwnedItems
	}
	if ps.ActiveSpecialContract != "" {
		s.ActiveSpecialContract = ps.ActiveSpecialContract
	}
	if ps.VP > 0 {
		s.VP = ps.VP
	}
	if ps.Radianite > 0 {
		s.Radianite = ps.Radianite
	}
	if ps.KingdomCredits > 0 {
		s.KingdomCredits = ps.KingdomCredits
	}
	if p, ok := s.Profiles[s.PUUID]; ok && p != nil {
		if p.Loadout != nil {
			s.Loadout = cloneMap(p.Loadout)
			s.Loadout["Subject"] = s.PUUID
		}
		if p.OwnedItems != nil {
			s.OwnedItems = cloneOwnedItems(p.OwnedItems)
		}
		if p.ActiveSpecialContract != "" {
			s.ActiveSpecialContract = p.ActiveSpecialContract
		}
		if p.VP > 0 {
			s.VP = p.VP
		}
		if p.Radianite > 0 {
			s.Radianite = p.Radianite
		}
		if p.KingdomCredits > 0 {
			s.KingdomCredits = p.KingdomCredits
		}
	} else if s.PUUID != "" {
		s.Profiles[s.PUUID] = s.snapshotProfileLocked()
	}
	s.PartyState = defaultParty(s.PartyID, s.PUUID, s.Version)
}

func (s *State) Save() {
	s.Mu.Lock()
	if s.Profiles == nil {
		s.Profiles = map[string]*AccountProfile{}
	}
	if s.PUUID != "" {
		s.Profiles[s.PUUID] = s.snapshotProfileLocked()
	}
	profilesCopy := make(map[string]*AccountProfile, len(s.Profiles))
	for k, v := range s.Profiles {
		if v != nil {
			cp := *v
			cp.Loadout = cloneMap(v.Loadout)
			cp.OwnedItems = cloneOwnedItems(v.OwnedItems)
			profilesCopy[k] = &cp
		}
	}
	ps := persistedState{
		PUUID:                 s.PUUID,
		GameName:              s.GameName,
		TagLine:               s.TagLine,
		Version:               s.Version,
		Loadout:               cloneMap(s.Loadout),
		Preferences:           s.Preferences,
		OwnedItems:            cloneOwnedItems(s.OwnedItems),
		Profiles:              profilesCopy,
		ActiveSpecialContract: s.ActiveSpecialContract,
		UnlockAll:             s.UnlockAll,
		VP:                    s.VP,
		Radianite:             s.Radianite,
		KingdomCredits:        s.KingdomCredits,
	}
	s.Mu.Unlock()

	raw, err := json.MarshalIndent(ps, "", "  ")
	if err != nil {
		return
	}
	p := stateFilePath()
	_ = os.MkdirAll(filepath.Dir(p), 0o755)
	_ = os.WriteFile(p, raw, 0o644)
}

func (s *State) CaptureClientVersion(ver string) {
	ver = strings.TrimSpace(ver)
	if ver == "" {
		return
	}
	s.Mu.Lock()
	changed := s.Version != ver
	if changed {
		s.Version = ver
		if s.PartyState != nil {
			s.PartyState["ClientVersion"] = ver
		}
	}
	s.Mu.Unlock()
	if changed {
		s.Save()
	}
}

func (s *State) SetProfile(gameName, tagLine, puuid string) {
	s.Mu.Lock()
	if s.Profiles == nil {
		s.Profiles = map[string]*AccountProfile{}
	}
	if s.PUUID != "" {
		s.Profiles[s.PUUID] = s.snapshotProfileLocked()
	}

	gn := strings.TrimSpace(gameName)
	tl := strings.TrimSpace(strings.TrimPrefix(tagLine, "#"))
	id := strings.TrimSpace(puuid)

	if id == "" {
		id = s.PUUID
	}
	oldPUUID := s.PUUID
	s.PUUID = id
	if gn != "" {
		s.GameName = gn
	}
	if tl != "" {
		s.TagLine = tl
	}

	if existing, ok := s.Profiles[id]; ok && existing != nil {
		if existing.GameName != "" && gn == "" {
			s.GameName = existing.GameName
		}
		if existing.TagLine != "" && tl == "" {
			s.TagLine = existing.TagLine
		}
		if existing.Loadout != nil {
			s.Loadout = cloneMap(existing.Loadout)
			s.Loadout["Subject"] = id
		} else {
			s.Loadout = defaultLoadout(id)
		}
		if existing.OwnedItems != nil {
			s.OwnedItems = cloneOwnedItems(existing.OwnedItems)
		} else {
			s.OwnedItems = map[string][]string{}
		}
		if existing.ActiveSpecialContract != "" {
			s.ActiveSpecialContract = existing.ActiveSpecialContract
		} else {
			s.ActiveSpecialContract = "00000000-0000-0000-0000-000000000000"
		}
		if existing.VP > 0 {
			s.VP = existing.VP
		} else {
			s.VP = 100000
		}
		if existing.Radianite > 0 {
			s.Radianite = existing.Radianite
		} else {
			s.Radianite = 1000
		}
		if existing.KingdomCredits > 0 {
			s.KingdomCredits = existing.KingdomCredits
		} else {
			s.KingdomCredits = 10000
		}
	} else if id != oldPUUID {
		s.Loadout = defaultLoadout(id)
		s.OwnedItems = map[string][]string{}
		s.ActiveSpecialContract = "00000000-0000-0000-0000-000000000000"
		s.VP = 100000
		s.Radianite = 1000
		s.KingdomCredits = 10000
		s.Profiles[id] = s.snapshotProfileLocked()
	}

	s.PartyState = defaultParty(s.PartyID, s.PUUID, s.Version)
	s.Mu.Unlock()
	s.Save()
}

func MakeFakeJWT(claims map[string]any) string {
	hdr, _ := json.Marshal(map[string]any{"alg": "RS256", "typ": "JWT", "kid": "nihon-val"})
	pay, _ := json.Marshal(claims)
	return base64.RawURLEncoding.EncodeToString(hdr) + "." +
		base64.RawURLEncoding.EncodeToString(pay) + "." +
		base64.RawURLEncoding.EncodeToString([]byte("nihon-signature"))
}

func (s *State) AccessToken() string {
	now := time.Now().UTC().Unix()
	return MakeFakeJWT(map[string]any{
		"sub":  s.PUUID,
		"iss":  "https://auth.riotgames.com",
		"aud":  "valorant-client",
		"iat":  now,
		"exp":  now + 86400,
		"cid":  "valorant-client",
		"ppid": s.PUUID,
		"scp":  []string{"openid", "offline_access", "account", "link", "lol_region", "email", "profile"},
		"dat":  map[string]any{"r": s.Region, "c": "valorant-client", "u": s.PUUID},
		"acct": map[string]any{"type": 0, "state": "ENABLED", "adm": false, "game_name": s.GameName, "tag_line": s.TagLine, "created_at": 1600000000000},
		"aff":  map[string]any{"pbe": "eu", "live": "eu"},
	})
}

func (s *State) EntitlementsToken() string {
	now := time.Now().UTC().Unix()
	return MakeFakeJWT(map[string]any{
		"sub": s.PUUID,
		"iss": "https://entitlements.auth.riotgames.com",
		"iat": now,
		"exp": now + 86400,
		"jti": "nihon-entitlements",
	})
}

func defaultLoadout(puuid string) map[string]any {
	return map[string]any{
		"Subject": puuid,
		"Version": 1,
		"Guns": []map[string]any{
			{"ID": "9c82e19d-4575-0200-1a81-3eacf00cf872", "SkinID": "27f21d97-4c4b-bd1c-7808-158405953c56", "SkinLevelID": "f454efd1-49cb-372f-7096-d394df615308", "ChromaID": "c9f440e9-4c93-4e20-b410-81c98a3b4827", "Attachments": []any{}},
			{"ID": "ee8e8d15-496b-07ac-e5f6-8fae5d4c7b1a", "SkinID": "3c7b4059-4e65-5f2b-3c3d-a9b0e202c31c", "SkinLevelID": "80b97f9a-498d-68c0-9b4f-369546b77f88", "ChromaID": "5d2219e8-4f3b-b37f-0e66-19a11e62d3ef", "Attachments": []any{}},
			{"ID": "29a0cfab-485b-f5d5-779a-b59f85e204a8", "SkinID": "2b7c32a1-432b-5b8d-4908-8995a9dc6b28", "SkinLevelID": "02234625-4457-2916-9514-6b81c4c57941", "ChromaID": "3516c49f-4e3a-4b4e-8d19-28b4238849a6", "Attachments": []any{}},
			{"ID": "2f59173c-4bed-b6c3-2191-dea9b58be9c7", "SkinID": "9d60448a-4e24-7169-2429-619f1224777d", "SkinLevelID": "28733610-4b40-778e-3f4a-53993d7d1c1d", "ChromaID": "6763b142-4867-237e-173d-53b2192b1d9b", "Attachments": []any{}},
		},
		"Sprays": []map[string]any{
			{"EquipSlotID": "0814b2fe-4512-60a4-5288-1fbdcec6ca48", "SprayID": "0a6db78c-48b9-a32d-c47a-82be597584c1", "SprayLevelID": nil},
			{"EquipSlotID": "04af080a-4071-452b-6110-088022263862", "SprayID": "0a6db78c-48b9-a32d-c47a-82be597584c1", "SprayLevelID": nil},
			{"EquipSlotID": "5863985e-43ac-b05d-cb2d-139e72970014", "SprayID": "0a6db78c-48b9-a32d-c47a-82be597584c1", "SprayLevelID": nil},
		},
		"Identity": map[string]any{
			"PlayerCardID":           "9fb348bc-41a0-91ad-8a3e-818035c4e561",
			"PlayerTitleID":          "d13e579c-435e-44d4-cec2-6eae5a3c5ed4",
			"AccountLevel":           100,
			"PreferredLevelBorderID": "00000000-0000-0000-0000-000000000000",
			"HideAccountLevel":       false,
		},
		"Incognito": false,
	}
}

func defaultParty(partyID, puuid, version string) map[string]any {
	return map[string]any{
		"ID":                    partyID,
		"MUCName":               partyID + "@ares-parties.eu1.pvp.net",
		"VoiceRoomID":           partyID,
		"Version":               1,
		"ClientVersion":         version,
		"State":                 "DEFAULT",
		"PreviousState":         "DEFAULT",
		"StateTransitionReason": "CreateParty",
		"Accessibility":         "CLOSED",
		"Members": []map[string]any{
			{
				"Subject":         puuid,
				"CompetitiveTier": 27,
				"PlayerIdentity": map[string]any{
					"Subject":                puuid,
					"PlayerCardID":           "9fb348bc-41a0-91ad-8a3e-818035c4e561",
					"PlayerTitleID":          "d13e579c-435e-44d4-cec2-6eae5a3c5ed4",
					"AccountLevel":           100,
					"PreferredLevelBorderID": "00000000-0000-0000-0000-000000000000",
					"Incognito":              false,
					"HideAccountLevel":       false,
				},
				"SeasonalBadgeInfo":                   nil,
				"IsOwner":                             true,
				"QueueEligibleRemainingAccountLevels": 0,
				"Pings": []map[string]any{
					{"Ping": 18, "GamePodID": "aresriot.aws-rclusterprod-euc1-1.eu-gp-frankfurt-1"},
				},
				"IsReady":         true,
				"IsModerator":     false,
				"UseBroadcastHUD": false,
				"PlatformType":    "PC",
			},
		},
		"CustomGameData": map[string]any{
			"Settings": map[string]any{
				"Map":       "/Game/Maps/Ascent/Ascent",
				"Mode":      "/Game/GameModes/Bomb/BombGameMode.BombGameMode_C",
				"UseBots":   false,
				"GamePod":   "aresriot.aws-rclusterprod-euc1-1.eu-gp-frankfurt-1",
				"GameRules": map[string]any{"AllowGameModifiers": "true", "IsOvertimeWinByTwo": "true", "PlayOutAllRounds": "false", "SkipMatchHistory": "false", "TournamentMode": "false"},
			},
			"Membership": map[string]any{
				"teamOne":        []map[string]any{{"Subject": puuid}},
				"teamTwo":        []any{},
				"teamSpectate":   []any{},
				"teamOneCoaches": []any{},
				"teamTwoCoaches": []any{},
			},
			"MaxPartySize":          10,
			"AutobalanceEnabled":    false,
			"AutobalanceMinPlayers": 0,
			"HasRecoveryData":       false,
		},
		"MatchmakingData": map[string]any{
			"QueueID": "unrated",
			"PreferredGamePods": []string{
				"aresriot.aws-rclusterprod-euc1-1.eu-gp-frankfurt-1",
			},
			"SkillDisparityRRPenalty": 0,
		},
		"Invites":              nil,
		"Requests":             []any{},
		"QueueEntryTime":       "0001-01-01T00:00:00Z",
		"ErrorNotification":    map[string]any{"ErrorType": "", "ErroredPlayers": nil},
		"RestrictedSeconds":    0,
		"EligibleQueues":       []string{"unrated", "competitive", "swiftplay", "spikerush", "deathmatch", "hurm", "custom"},
		"QueueIneligibilities": []any{},
		"CheatData":            map[string]any{"GamePodOverride": "", "ForcePostGameProcessing": false},
		"HydratedStrings":      []any{},
		"AccountLevel":         100,
	}
}

func WriteJSON(w http.ResponseWriter, status int, payload any) {
	b, err := json.Marshal(payload)
	if err != nil {
		w.Header().Set("Content-Type", "application/json; charset=utf-8")
		w.WriteHeader(http.StatusInternalServerError)
		_, _ = w.Write([]byte(`{"error":"json_marshal_failed"}`))
		return
	}
	w.Header().Set("Content-Type", "application/json; charset=utf-8")
	w.Header().Set("Content-Length", strconv.Itoa(len(b)))
	w.WriteHeader(status)
	_, _ = w.Write(b)
}

func EndpointsCatalog() []EndpointDef {
	return []EndpointDef{
		{Method: "GET", Path: "/rso-auth/v1/authorization/access-token", Service: "Riot Remoting", Description: "Riot Client RSO access token (HTTPS :8888)"},
		{Method: "GET", Path: "/entitlements/v1/token", Service: "Riot Remoting", Description: "Riot Client entitlements JWT (HTTPS :8888)"},
		{Method: "GET", Path: "/chat/v1/session", Service: "Riot Remoting", Description: "Riot Client local chat session"},
		{Method: "GET", Path: "/riotclient/region-locale", Service: "Riot Remoting", Description: "Riot Client region and locale"},
		{Method: "GET", Path: "/api/v1/config/player", Service: "Client Config", Description: "VALORANT clientconfig.rpg.riotgames.com player config"},
		{Method: "GET", Path: "/v1/config/eu", Service: "Shared", Description: "VALORANT shared EU deployment config"},
		{Method: "GET", Path: "/content-service/v2/content", Service: "Shared", Description: "VALORANT content catalog (Acts, Maps, Agents)"},
		{Method: "GET", Path: "/personalization/v2/players/{puuid}/playerloadout", Service: "PD", Description: "Player weapon skins, sprays, card & title loadout"},
		{Method: "GET", Path: "/store/v1/entitlements/{puuid}", Service: "Store", Description: "Player owned cosmetics & entitlements"},
		{Method: "GET", Path: "/store/v1/wallet/{puuid}", Service: "Store", Description: "Player VP, Radianite & Kingdom Credits wallet"},
		{Method: "GET", Path: "/store/v2/storefront/{puuid}", Service: "Store", Description: "Featured bundle & daily shop offers"},
		{Method: "GET", Path: "/account-xp/v1/players/{puuid}", Service: "PD", Description: "Account level & XP progress"},
		{Method: "GET", Path: "/contracts/v1/contracts/{puuid}", Service: "Contracts", Description: "Agent contracts, Battle Pass & missions"},
		{Method: "PUT", Path: "/name-service/v2/players", Service: "PD", Description: "Resolve PUUIDs to Riot ID GameName#TagLine"},
		{Method: "GET", Path: "/parties/v1/players/{puuid}", Service: "GLZ", Description: "Current VALORANT party & custom game lobby"},
		{Method: "POST", Path: "/collector/v2/events", Service: "Telemetry", Description: "Riot telemetry event sink"},
	}
}