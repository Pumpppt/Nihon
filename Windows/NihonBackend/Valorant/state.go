package valorant

import (
	"encoding/base64"
	"encoding/json"
	"net/http"
	"sync"
	"time"
)

type EndpointDef struct {
	Method      string
	Path        string
	Service     string
	Description string
}

type State struct {
	Mu              sync.RWMutex
	PUUID           string
	GameName        string
	TagLine         string
	Region          string
	Shard           string
	Locale          string
	PartyID         string
	Version         string
	Loadout         map[string]any
	PartyState      map[string]any
	VP              int
	Radianite       int
	KingdomCredits  int
	AccountLevel    int
	AccountXP       int
}

func NewState() *State {
	puuid := "f364fe90-de87-5962-bfcd-e1babb170e0a"
	partyID := "11111111-2222-3333-4444-555555555555"
	s := &State{
		PUUID:          puuid,
		GameName:       "Nihon",
		TagLine:        "0001",
		Region:         "eu",
		Shard:          "eu",
		Locale:         "fr_FR",
		PartyID:        partyID,
		Version:        "release-04.11-shipping-9-720764",
		VP:             100000,
		Radianite:      1000,
		KingdomCredits: 10000,
		AccountLevel:   100,
		AccountXP:      2500,
	}
	s.Loadout = defaultLoadout(puuid)
	s.PartyState = defaultParty(partyID, puuid, s.Version)
	return s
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
		"sub":   s.PUUID,
		"iss":   "https://auth.riotgames.com",
		"aud":   "valorant-client",
		"iat":   now,
		"exp":   now + 86400,
		"cid":   "valorant-client",
		"ppid":  nil,
		"scp":   []string{"openid", "offline_access", "account", "link", "lol_region", "email", "profile"},
		"dat":   map[string]any{"r": s.Region, "c": "valorant-client"},
		"acct":  map[string]any{"type": 0, "state": "ENABLED", "adm": false, "game_name": s.GameName, "tag_line": s.TagLine, "created_at": 1600000000000},
		"aff":   map[string]any{"pbe": "eu", "live": "eu"},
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
		"ID":                       partyID,
		"MUCName":                  partyID + "@ares-parties.eu1.pvp.net",
		"VoiceRoomID":              partyID,
		"Version":                  1,
		"ClientVersion":            version,
		"Members": []map[string]any{
			{
				"Subject": puuid,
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
				"SeasonalBadgeInfo": nil,
				"IsOwner":           true,
				"QueueEligibleRemainingAccountLevels": 0,
				"Pings": []map[string]any{
					{"Ping": 18, "GamePodID": "aresriot.aws-rclusterprod-euc1-1.eu-gp-frankfurt-1"},
				},
				"IsReady":     true,
				"IsModerator": false,
				"UseBroadcastHUD": false,
				"PlatformType":    "PC",
			},
		},
		"State":                    "DEFAULT",
		"PreviousState":            "DEFAULT",
		"StateTransitionReason":    "CreateParty",
		"Accessibility":            "CLOSED",
		"CustomGameData": map[string]any{
			"Settings": map[string]any{
				"Map":        "/Game/Maps/Ascent/Ascent",
				"Mode":       "/Game/GameModes/Bomb/BombGameMode.BombGameMode_C",
				"UseBots":    false,
				"GamePod":    "aresriot.aws-rclusterprod-euc1-1.eu-gp-frankfurt-1",
				"GameRules":  map[string]any{"AllowGameModifiers": "true", "IsOvertimeWinByTwo": "true", "PlayOutAllRounds": "false", "SkipMatchHistory": "false", "TournamentMode": "false"},
			},
			"Membership": map[string]any{
				"teamOne":   []map[string]any{{"Subject": puuid}},
				"teamTwo":   []any{},
				"teamSpectate": []any{},
				"teamOneCoaches": []any{},
				"teamTwoCoaches": []any{},
			},
			"MaxPartySize": 10,
			"AutobalanceEnabled": false,
			"AutobalanceMinPlayers": 0,
			"HasRecoveryData": false,
		},
		"MatchmakingData": map[string]any{
			"QueueID": "unrated",
			"PreferredGamePods": []string{
				"aresriot.aws-rclusterprod-euc1-1.eu-gp-frankfurt-1",
			},
			"SkillDisparityRRPenalty": 0,
		},
		"Invites":            nil,
		"Requests":           []any{},
		"QueueEntryTime":     "0001-01-01T00:00:00Z",
		"ErrorNotification":  map[string]any{"ErrorType": "", "ErroredPlayers": nil},
		"RestrictedSeconds":  0,
		"EligibleQueues":     []string{"unrated", "competitive", "spikerush", "deathmatch", "custom"},
		"QueueIneligibilities": []any{},
		"CheatData":          map[string]any{"GamePodOverride": "", "ForcePostGameProcessing": false},
		"HydratedStrings":    []any{},
		"AccountLevel":       100,
	}
}

func WriteJSON(w http.ResponseWriter, status int, payload any) {
	w.Header().Set("Content-Type", "application/json; charset=utf-8")
	w.WriteHeader(status)
	_ = json.NewEncoder(w).Encode(payload)
}

func EndpointsCatalog() []EndpointDef {
	return []EndpointDef{
		{Method: "GET", Path: "/rso-auth/v1/authorization/access-token", Service: "Riot Remoting", Description: "Riot Client RSO access token (HTTPS :8888)"},
		{Method: "GET", Path: "/entitlements/v1/token", Service: "Riot Remoting", Description: "Riot Client entitlements JWT (HTTPS :8888)"},
		{Method: "GET", Path: "/chat/v1/session", Service: "Riot Remoting", Description: "Riot Client local chat session"},
		{Method: "GET", Path: "/riotclient/region-locale", Service: "Riot Remoting", Description: "Riot Client region and locale"},
		{Method: "GET", Path: "/api/v1/config/player", Service: "Client Config", Description: "VALORANT clientconfig.rpg.riotgames.com player config"},
		{Method: "GET", Path: "/v1/config/eu", Service: "Shared", Description: "VALORANT shared EU deployment config"},
		{Method: "GET", Path: "/v1/content", Service: "Shared", Description: "VALORANT content catalog (Acts, Maps, Agents)"},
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
