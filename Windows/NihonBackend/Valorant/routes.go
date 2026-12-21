package valorant

import (
	"encoding/json"
	"io"
	"net/http"
	"strings"
	"time"
)

func (b *Backend) buildClientConfig(region string) map[string]any {
	return map[string]any{
		"chat.affinities": map[string]any{
			"eu1": "eu1.chat.si.riotgames.com",
		},
		"chat.port":                       5223,
		"chat.use_tls":                    true,
		"rms.affinities": map[string]any{
			"eu": "wss://eu.edge.rms.si.riotgames.com:443",
		},
		"valorant.client.enable_vanguard": true,
		"valorant.client.region":          region,
		"valorant.client.shard":           region,
		"valorant.client.game_shard_zone": "eu",
		"valorant.client.platform_url":    "https://pd.eu.a.pvp.net",
		"valorant.client.shared_url":      "https://shared.eu.a.pvp.net",
		"valorant.client.glz_url":         "https://glz-eu-1.eu.a.pvp.net",
	}
}

func (b *Backend) RouteHTTP(w http.ResponseWriter, r *http.Request) (catalogKey, category string, handled bool) {
	p := r.URL.Path
	s := b.State

	switch {
	case p == "/userinfo":
		s.Mu.RLock()
		puuid, gn, tl, locale := s.PUUID, s.GameName, s.TagLine, s.Locale
		s.Mu.RUnlock()
		WriteJSON(w, http.StatusOK, map[string]any{
			"country":               "fra",
			"sub":                   puuid,
			"email_verified":        true,
			"country_at":            1600000000000,
			"pw":                    map[string]any{"cng_at": 1600000000000, "reset": false, "must_reset": false},
			"phone_number_verified": false,
			"account_verified":      true,
			"player_locale":         locale,
			"acct": map[string]any{
				"type":       0,
				"state":      "ENABLED",
				"adm":        false,
				"game_name":  gn,
				"tag_line":   tl,
				"created_at": 1600000000000,
			},
			"age": 25,
			"jti": "nihon-userinfo",
			"affinity": map[string]any{
				"pp":   "eu",
				"live": "eu",
				"pbe":  "eu",
			},
			"ban": map[string]any{
				"restrictions": []any{},
			},
		})
		return "GET /userinfo", "Valorant Auth", true

	case strings.HasPrefix(p, "/collector/"), strings.HasPrefix(p, "/v1/accounts/") && strings.HasSuffix(p, "/events"):
		WriteJSON(w, http.StatusOK, map[string]any{"status": "ok"})
		return "POST /collector/v2/events", "Valorant Telemetry", true

	case strings.HasPrefix(p, "/api/v1/config/"):
		s.Mu.RLock()
		reg := s.Region
		s.Mu.RUnlock()
		WriteJSON(w, http.StatusOK, b.buildClientConfig(reg))
		return "GET /api/v1/config/player", "Valorant Config", true

	case strings.HasPrefix(p, "/v1/config/"):
		WriteJSON(w, http.StatusOK, map[string]any{
			"LastApplication": time.Now().UTC().Format(time.RFC3339),
			"Collapsed": map[string]any{
				"ARES_MOC_ENABLED":                           "true",
				"CLIENT.ICONS.ENABLED":                       "true",
				"CLIENT_LEADERBOARDS_ENABLED":                "true",
				"GAME_ALLOW_CONSOLE":                         "true",
				"GAME_ALLOW_DEVELOPER_MENU":                  "true",
				"GAME_DISABLED_DEATHMATCH_WEAPONS":           "",
				"GAME_DISABLED_SKINS_WEAPONS":                "",
				"GAME_PERFREPORTING_ENABLED":                 "false",
				"GAME_REMOTE_MOVE_INTERP_ENABLED":            "true",
				"GAME_ROAMINGSETTINGS_ENABLED":               "true",
				"GAME_ROAMINGSETTINGS_KEY":                   "RoamingSet",
				"GAME_ROAMINGSETTINGS_STORAGEURL":            "https://playerpreferences.riotgames.com/playerPref/v3/getPreference",
				"MAP_PRELOADING_ENABLED":                     "true",
				"NAMECHECK_PLATFORM_REGION":                  "EU",
				"NAMECHECK_PLATFORM_URL":                     "https://api.account.riotgames.com/aliases/v1/active",
				"PARTY_OWNER_SESSION_LOOP_ENABLED":           "true",
				"PARTY_READY_CHECK_ENABLED":                  "true",
				"PING_V2_ENABLED":                            "false",
				"ping.useGamePodsFromParties":                "true",
				"ping.gamePods":                              "aresriot.aws-rclusterprod-euc1-1.eu-gp-frankfurt-1",
				"ping.address.aresriot.aws-rclusterprod-euc1-1.eu-gp-frankfurt-1": "127.0.0.1",
				"ping.update.interval":                       "60",
				"ping.packet.count":                          "1",
				"ping.packet.rounds":                         "1",
				"ping.timeout.seconds":                       "2",
				"QUEUE_SERVICE_ENABLED":                      "true",
				"RIOT_CLIENT_VANGUARD_ENABLED":               "true",
				"SHARED_CONFIG_REFRESH_SECONDS":              "300",
				"SOCIAL_ENABLED":                             "true",
				"STORE_SCREEN_ENABLED":                       "true",
				"TOURNAMENT_MODE_ENABLED":                    "true",
				"VANGUARD_ENABLED":                           "true",
				"PLAYER_FEEDBACK_TOOL_URL":                   "https://pd.eu.a.pvp.net",
				"playerfeedbacktool.url":                     "https://pd.eu.a.pvp.net",
				"playerfeedbacktool.accessurl":               "https://pd.eu.a.pvp.net",
				"playerfeedbacktool.shard":                   "eu",
				"playerfeedbacktool.locale":                  "fr_FR",
				"VOICE_ENABLED":                              "false",
				"SERVICEURL_ACCOUNT_XP":                      "https://pd.eu.a.pvp.net",
				"SERVICEURL_AVS":                             "https://pd.eu.a.pvp.net",
				"SERVICEURL_CONTENT":                         "https://shared.eu.a.pvp.net",
				"SERVICEURL_CONTRACT_DEFINITIONS":            "https://pd.eu.a.pvp.net",
				"SERVICEURL_CONTRACTS":                       "https://pd.eu.a.pvp.net",
				"SERVICEURL_COREGAME":                        "https://glz-eu-1.eu.a.pvp.net",
				"SERVICEURL_DAILY_TICKET":                    "https://pd.eu.a.pvp.net",
				"SERVICEURL_FAVORITES":                       "https://pd.eu.a.pvp.net",
				"SERVICEURL_LATENCY":                         "https://shared.eu.a.pvp.net",
				"SERVICEURL_LOGINQUEUE":                      "https://pd.eu.a.pvp.net",
				"SERVICEURL_MASS_REWARDS":                    "https://pd.eu.a.pvp.net",
				"SERVICEURL_MATCHDETAILS":                    "https://pd.eu.a.pvp.net",
				"SERVICEURL_MATCHHISTORY":                    "https://pd.eu.a.pvp.net",
				"SERVICEURL_MATCHMAKING":                     "https://glz-eu-1.eu.a.pvp.net",
				"SERVICEURL_MMR":                             "https://pd.eu.a.pvp.net",
				"SERVICEURL_NAME":                            "https://pd.eu.a.pvp.net",
				"SERVICEURL_PARTY":                           "https://glz-eu-1.eu.a.pvp.net",
				"SERVICEURL_PATCHNOTES":                      "https://shared.eu.a.pvp.net",
				"SERVICEURL_PERSONALIZATION":                 "https://pd.eu.a.pvp.net",
				"SERVICEURL_PLAYERFEEDBACK":                  "https://pd.eu.a.pvp.net",
				"SERVICEURL_PREGAME":                         "https://glz-eu-1.eu.a.pvp.net",
				"SERVICEURL_RESTRICTIONS":                    "https://pd.eu.a.pvp.net",
				"SERVICEURL_ROSTER":                          "https://pd.eu.a.pvp.net",
				"SERVICEURL_SESSION":                         "https://glz-eu-1.eu.a.pvp.net",
				"SERVICEURL_STORE":                           "https://pd.eu.a.pvp.net",
				"SERVICEURL_TOURNAMENTS":                     "https://pd.eu.a.pvp.net",
				"loginqueue.enabled":                         "false",
				"loginqueue.allowreconnect":                  "true",
				"loginqueue.product":                         "valorant",
				"loginqueue.region":                          "eu",
				"loginqueue.clientname":                      "valorant",
				"cap.location":                               "https://eu.pp.riotgames.com/cap/v1/",
				"characterselect.debugwidgets.hide":          "false",
				"chat.mutedwords.enabled":                    "false",
				"chat.v3.enabled":                            "true",
				"collection.characters.enabled":              "true",
				"competitiveSeasonOffsetEndTime":             "0",
				"config.client.telemetry.samplerate":         "0",
				"content.filter.enabled":                     "false",
				"content.maps.disabled":                      "",
				"eula.acception.required":                    "false",
				"firespray.enabled":                          "true",
				"matchmaking.enabled":                        "true",
				"party.customgame.enabled":                   "true",
				"party.enabled":                              "true",
				"progression.enabled":                        "true",
				"store.enabled":                              "true",
			},
		})
		return "GET /v1/config/eu", "Valorant Shared", true

	case p == "/v1/content", p == "/content-service/v2/content", p == "/content-service/v3/content":
		now := time.Now().UTC()
		s.Mu.RLock()
		ver := s.Version
		s.Mu.RUnlock()
		WriteJSON(w, http.StatusOK, map[string]any{
			"Version":     ver,
			"DisabledIDs": []any{},
			"Seasons": []map[string]any{
				{
					"ID":        "3e47230a-463c-a301-eb7d-67bb60357d4f",
					"Name":      "EPISODE 4",
					"Type":      "episode",
					"StartTime": now.Add(-30 * 24 * time.Hour).Format(time.RFC3339),
					"EndTime":   now.Add(180 * 24 * time.Hour).Format(time.RFC3339),
					"IsActive":  true,
				},
				{
					"ID":        "67e373c7-48f7-b422-641b-079ace30b427",
					"Name":      "ACT 3",
					"Type":      "act",
					"StartTime": now.Add(-15 * 24 * time.Hour).Format(time.RFC3339),
					"EndTime":   now.Add(60 * 24 * time.Hour).Format(time.RFC3339),
					"IsActive":  true,
				},
			},
			"Events": []any{},
		})
		return "GET /content-service/v3/content", "Valorant Shared", true

	case strings.HasPrefix(p, "/session/v1/sessions/"):
		s.Mu.RLock()
		puuid := s.PUUID
		ver := s.Version
		s.Mu.RUnlock()
		WriteJSON(w, http.StatusOK, map[string]any{
			"subject":               puuid,
			"cxnState":              "CONNECTED",
			"clientID":              "valorant-client",
			"clientVersion":         ver,
			"loopState":             "MENUS",
			"loopStateMetadata":     "",
			"version":               1,
			"lastHeartbeatTime":     time.Now().UTC().Format(time.RFC3339),
			"expiredTime":           time.Now().UTC().Add(24 * time.Hour).Format(time.RFC3339),
			"heartbeatIntervalMillis": 60000,
			"playtimeNotification":  "",
			"playtimeMinutes":       0,
			"isRestricted":          false,
			"userinfoValidTime":     time.Now().UTC().Add(24 * time.Hour).Format(time.RFC3339),
			"restrictionType":       "",
			"clientPlatformInfo": map[string]any{
				"platformType":      "PC",
				"platformOS":        "Windows",
				"platformOSVersion": "10.0.26300.1.256.64bit",
				"platformChipset":   "Unknown",
			},
		})
		return "GET /session/v1/sessions/{puuid}", "Valorant GLZ", true

	case strings.HasPrefix(p, "/personalization/v2/players/") && strings.HasSuffix(p, "/playerloadout"):
		if r.Method == http.MethodPut {
			var incoming map[string]any
			if json.NewDecoder(r.Body).Decode(&incoming) == nil && incoming != nil {
				s.Mu.Lock()
				incoming["Subject"] = s.PUUID
				if v, ok := s.Loadout["Version"].(int); ok {
					incoming["Version"] = v + 1
				} else {
					incoming["Version"] = 2
				}
				s.Loadout = incoming
				out := s.Loadout
				s.Mu.Unlock()
				WriteJSON(w, http.StatusOK, out)
				return "PUT /personalization/v2/players/{puuid}/playerloadout", "Valorant PD", true
			}
		}
		s.Mu.RLock()
		out := s.Loadout
		s.Mu.RUnlock()
		WriteJSON(w, http.StatusOK, out)
		return "GET /personalization/v2/players/{puuid}/playerloadout", "Valorant PD", true

	case strings.HasPrefix(p, "/store/v1/wallet/"):
		s.Mu.RLock()
		vp, rad, kc := s.VP, s.Radianite, s.KingdomCredits
		s.Mu.RUnlock()
		WriteJSON(w, http.StatusOK, map[string]any{
			"Balances": map[string]int{
				"85ad13f7-3d1b-5128-9eb2-7cd8ee0b5741": vp,
				"e59aa87c-4cbf-517a-5983-6e81511be9b7": rad,
				"85ca954a-41f2-ce94-9b45-8ca3dd39a00d": kc,
			},
		})
		return "GET /store/v1/wallet/{puuid}", "Valorant Store", true

	case strings.HasPrefix(p, "/store/v1/entitlements/"):
		parts := strings.Split(strings.TrimPrefix(p, "/store/v1/entitlements/"), "/")
		itemTypeID := ""
		if len(parts) >= 2 {
			itemTypeID = parts[1]
		}
		WriteJSON(w, http.StatusOK, map[string]any{
			"ItemTypeID":   itemTypeID,
			"Entitlements": []any{},
		})
		return "GET /store/v1/entitlements/{puuid}", "Valorant Store", true

	case strings.HasPrefix(p, "/store/v2/storefront/"):
		WriteJSON(w, http.StatusOK, map[string]any{
			"FeaturedBundle": map[string]any{
				"Bundle": map[string]any{
					"ID":                      "00000000-0000-0000-0000-000000000000",
					"DataAssetID":             "00000000-0000-0000-0000-000000000000",
					"CurrencyID":              "85ad13f7-3d1b-5128-9eb2-7cd8ee0b5741",
					"Items":                   []any{},
					"DurationRemainingInSeconds": 86400,
					"WholesaleOnly":           false,
				},
				"Bundles":                 []any{},
				"BundleRemainingDurationInSeconds": 86400,
			},
			"SkinsPanelLayout": map[string]any{
				"SingleItemOffers":                         []any{},
				"SingleItemOffersRemainingDurationInSeconds": 86400,
			},
		})
		return "GET /store/v2/storefront/{puuid}", "Valorant Store", true

	case strings.HasPrefix(p, "/store/v1/offers"):
		WriteJSON(w, http.StatusOK, map[string]any{"Offers": []any{}, "UpgradeCurrencyOffers": []any{}})
		return "GET /store/v1/offers/", "Valorant Store", true

	case strings.HasPrefix(p, "/account-xp/v1/players/"):
		s.Mu.RLock()
		puuid, lvl, xp := s.PUUID, s.AccountLevel, s.AccountXP
		s.Mu.RUnlock()
		WriteJSON(w, http.StatusOK, map[string]any{
			"Version": 1,
			"Subject": puuid,
			"Progress": map[string]int{
				"Level": lvl,
				"XP":    xp,
			},
			"History":                 []any{},
			"LastTimeGrantedFirstWin": time.Now().UTC().Format(time.RFC3339),
			"NextTimeFirstWinAvailable": time.Now().UTC().Add(24 * time.Hour).Format(time.RFC3339),
		})
		return "GET /account-xp/v1/players/{puuid}", "Valorant PD", true

	case strings.HasPrefix(p, "/contracts/v1/contracts/"):
		s.Mu.RLock()
		puuid := s.PUUID
		s.Mu.RUnlock()
		WriteJSON(w, http.StatusOK, map[string]any{
			"Version":                1,
			"Subject":                puuid,
			"Contracts":              []any{},
			"ProcessedMatches":       []any{},
			"ActiveSpecialContract":  "",
			"Missions":               []any{},
			"MissionMetadata": map[string]any{
				"NPECompleted":        true,
				"WeeklyCheckpoint":    time.Now().UTC().Format(time.RFC3339),
				"WeeklyRefillTime":    time.Now().UTC().Add(7 * 24 * time.Hour).Format(time.RFC3339),
			},
		})
		return "GET /contracts/v1/contracts/{puuid}", "Valorant Contracts", true

	case p == "/contracts/v1/item-upgrades", p == "/contract-definitions/v3/item-upgrades", strings.HasPrefix(p, "/contract-definitions/"):
		WriteJSON(w, http.StatusOK, map[string]any{"Definitions": []any{}})
		return "GET /contract-definitions/v3/item-upgrades", "Valorant Contracts", true

	case strings.HasPrefix(p, "/mass-rewards/v1/players/"):
		s.Mu.RLock()
		puuid := s.PUUID
		s.Mu.RUnlock()
		WriteJSON(w, http.StatusOK, map[string]any{
			"Version":         1,
			"Subject":         puuid,
			"ProcessedGrants": []any{},
			"Grants":          []any{},
		})
		return "POST /mass-rewards/v1/players/{puuid}/reconcile", "Valorant PD", true

	case p == "/name-service/v2/players":
		s.Mu.RLock()
		puuid, gn, tl := s.PUUID, s.GameName, s.TagLine
		s.Mu.RUnlock()
		var ids []string
		if rawBody, err := io.ReadAll(r.Body); err == nil && len(rawBody) > 0 {
			if json.Unmarshal(rawBody, &ids) != nil {
				var wrapped struct {
					Subjects []string `json:"Subjects"`
					Players  []string `json:"Players"`
					IDs      []string `json:"Ids"`
				}
				if json.Unmarshal(rawBody, &wrapped) == nil {
					if len(wrapped.Subjects) > 0 {
						ids = wrapped.Subjects
					} else if len(wrapped.Players) > 0 {
						ids = wrapped.Players
					} else if len(wrapped.IDs) > 0 {
						ids = wrapped.IDs
					}
				}
			}
		}
		if len(ids) == 0 {
			ids = []string{puuid}
		}
		out := make([]map[string]any, 0, len(ids))
		for _, id := range ids {
			out = append(out, map[string]any{
				"DisplayName": gn + "#" + tl,
				"Subject":     id,
				"GameName":    gn,
				"TagLine":     tl,
			})
		}
		if r.Method == http.MethodPost {
			WriteJSON(w, http.StatusOK, map[string]any{
				"Players":     out,
				"DisplayName": gn + "#" + tl,
				"Subject":     ids[0],
				"GameName":    gn,
				"TagLine":     tl,
			})
			return "POST /name-service/v2/players", "Valorant PD", true
		}
		WriteJSON(w, http.StatusOK, out)
		return "PUT /name-service/v2/players", "Valorant PD", true

	case strings.HasPrefix(p, "/mmr/v1/players/"):
		s.Mu.RLock()
		puuid := s.PUUID
		s.Mu.RUnlock()
		WriteJSON(w, http.StatusOK, map[string]any{
			"Version":                 1,
			"Subject":                 puuid,
			"NewPlayerExperienceFinished": true,
			"QueueSkills":             map[string]any{},
			"LatestCompetitiveUpdate": map[string]any{},
			"IsLeaderboardAnonymized": false,
			"IsActRankBadgeHidden":    false,
		})
		return "GET /mmr/v1/players/{puuid}", "Valorant PD", true

	case strings.HasPrefix(p, "/login-queue/"):
		WriteJSON(w, http.StatusOK, map[string]any{
			"token": s.AccessToken(),
		})
		return "POST /login-queue/v2/login", "Valorant LoginQueue", true

	case strings.HasPrefix(p, "/session/v1/sessions/"), strings.HasPrefix(p, "/session/v2/sessions/"):
		s.Mu.RLock()
		puuid, ver := s.PUUID, s.Version
		s.Mu.RUnlock()
		now := time.Now().UTC()
		WriteJSON(w, http.StatusOK, map[string]any{
			"subject":                 puuid,
			"cxnState":                "CONNECTED",
			"clientID":                "valorant-client",
			"clientVersion":           ver,
			"loopState":               "MENUS",
			"loopStateMetadata":       "",
			"version":                 1,
			"lastHeartbeatTime":       now.Format(time.RFC3339),
			"expiredTime":             now.Add(24 * time.Hour).Format(time.RFC3339),
			"heartbeatIntervalMillis": 60000,
			"playtimeNotification":    "",
			"playtimeMinutes":         0,
			"isRestricted":            false,
			"userinfoValidTime":       now.Format(time.RFC3339),
			"restrictionType":         "",
			"clientPlatformInfo": map[string]any{
				"platformType":      "PC",
				"platformOS":        "Windows",
				"platformOSVersion": "10.0.26300.1.256.64bit",
				"platformChipset":   "Unknown",
			},
		})
		return "GET /session/v1/sessions/{puuid}", "Valorant Session", true

	case strings.HasPrefix(p, "/parties/v1/players/"):
		s.Mu.RLock()
		puuid, partyID := s.PUUID, s.PartyID
		s.Mu.RUnlock()
		WriteJSON(w, http.StatusOK, map[string]any{
			"Subject":        puuid,
			"Version":        1,
			"CurrentPartyID": partyID,
			"Invites":        nil,
			"Requests":       []any{},
			"PlatformInfo": map[string]any{
				"platformType":      "PC",
				"platformOS":        "Windows",
				"platformOSVersion": "10.0.26300.1.256.64bit",
				"platformChipset":   "Unknown",
			},
		})
		return "GET /parties/v1/players/{puuid}", "Valorant GLZ", true

	case p == "/parties/v1/parties/customgameconfigs":
		WriteJSON(w, http.StatusOK, map[string]any{
			"Enabled": true,
			"EnabledMaps": []string{
				"/Game/Maps/Ascent/Ascent",
				"/Game/Maps/Bonsai/Bonsai",
				"/Game/Maps/Canyon/Canyon",
				"/Game/Maps/Duality/Duality",
				"/Game/Maps/Foxtrot/Foxtrot",
				"/Game/Maps/Port/Port",
				"/Game/Maps/Poveglia/Poveglia",
				"/Game/Maps/Triad/Triad",
			},
			"EnabledModes": []string{
				"/Game/GameModes/Bomb/BombGameMode.BombGameMode_C",
				"/Game/GameModes/Deathmatch/DeathmatchGameMode.DeathmatchGameMode_C",
				"/Game/GameModes/QuickBomb/QuickBombGameMode.QuickBombGameMode_C",
				"/Game/GameModes/GunGame/GunGameTeamsGameMode.GunGameTeamsGameMode_C",
				"/Game/GameModes/OneForAll/OneForAll_GameMode.OneForAll_GameMode_C",
			},
			"Queues": []map[string]any{
				{
					"QueueID":                               "unrated",
					"Enabled":                               true,
					"TeamSize":                              5,
					"NumTeams":                              2,
					"MaxPartySize":                          5,
					"MinPartySize":                          1,
					"InvalidPartySizes":                     []int{},
					"MaxPartySizeHighSkill":                 5,
					"HighSkillTier":                         21,
					"MaxSkillTier":                          0,
					"AllowFullPartyBypassSkillRestrictions": true,
					"ApplyRRPenaltyToFullParty":             false,
					"AllowFiveStackRestrictions":            false,
					"Mode":                                  "/Game/GameModes/Bomb/BombGameMode.BombGameMode_C",
					"IsRanked":                              false,
					"IsTournament":                          false,
					"IsTournamentV2":                        false,
					"RequireRoster":                         false,
					"Priority":                              1,
					"UseAccountLevelRequirement":            false,
					"MinimumAccountLevelRequired":           0,
					"GameRules":                             map[string]any{},
					"SupportedPlatformTypes":                []string{"PC"},
					"DisabledContent":                       []any{},
					"NextScheduleChangeSeconds":             0,
					"TimeUntilNextScheduleChangeSeconds":    0,
					"MapWeights": []string{
						"/Game/Maps/Ascent/Ascent:1",
						"/Game/Maps/Duality/Duality:1",
						"/Game/Maps/Triad/Triad:1",
						"/Game/Maps/Bonsai/Bonsai:1",
						"/Game/Maps/Port/Port:1",
						"/Game/Maps/Foxtrot/Foxtrot:1",
						"/Game/Maps/Canyon/Canyon:1",
					},
				},
				{
					"QueueID":                "competitive",
					"Enabled":                true,
					"TeamSize":               5,
					"NumTeams":               2,
					"MaxPartySize":           5,
					"MinPartySize":           1,
					"InvalidPartySizes":      []int{4},
					"Mode":                   "/Game/GameModes/Bomb/BombGameMode.BombGameMode_C",
					"IsRanked":               true,
					"SupportedPlatformTypes": []string{"PC"},
					"MapWeights":             []string{"/Game/Maps/Ascent/Ascent:1"},
				},
				{
					"QueueID":                "deathmatch",
					"Enabled":                true,
					"TeamSize":               1,
					"NumTeams":               12,
					"MaxPartySize":           1,
					"MinPartySize":           1,
					"Mode":                   "/Game/GameModes/Deathmatch/DeathmatchGameMode.DeathmatchGameMode_C",
					"IsRanked":               false,
					"SupportedPlatformTypes": []string{"PC"},
					"MapWeights":             []string{"/Game/Maps/Ascent/Ascent:1"},
				},
				{
					"QueueID":                "spikerush",
					"Enabled":                true,
					"TeamSize":               5,
					"NumTeams":               2,
					"MaxPartySize":           5,
					"MinPartySize":           1,
					"Mode":                   "/Game/GameModes/QuickBomb/QuickBombGameMode.QuickBombGameMode_C",
					"IsRanked":               false,
					"SupportedPlatformTypes": []string{"PC"},
					"MapWeights":             []string{"/Game/Maps/Ascent/Ascent:1"},
				},
			},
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

	case strings.HasPrefix(p, "/parties/v1/parties/"):
		s.Mu.RLock()
		party := s.PartyState
		s.Mu.RUnlock()
		WriteJSON(w, http.StatusOK, party)
		return "GET /parties/v1/parties/{partyId}", "Valorant GLZ", true

	case strings.HasPrefix(p, "/pregame/v1/players/"), strings.HasPrefix(p, "/core-game/v1/players/"):
		WriteJSON(w, http.StatusNotFound, map[string]any{"httpStatus": 404, "errorCode": "RESOURCE_NOT_FOUND", "message": "Player not in match"})
		return "GET " + p, "Valorant GLZ", true

	case p == "/restrictions/v3/penalties":
		s.Mu.RLock()
		puuid := s.PUUID
		s.Mu.RUnlock()
		WriteJSON(w, http.StatusOK, map[string]any{"Subject": puuid, "Penalties": []any{}, "Version": 1})
		return "GET /restrictions/v3/penalties", "Valorant PD", true

	case strings.HasPrefix(p, "/daily-ticket/v1/"):
		WriteJSON(w, http.StatusOK, map[string]any{"DailyRewards": map[string]any{"RemainingLifetimeSeconds": 86400, "BonusMilestones": []any{}}})
		return "GET /daily-ticket/v1/{puuid}", "Valorant PD", true

	case strings.HasPrefix(p, "/match-history/v1/history/"):
		s.Mu.RLock()
		puuid := s.PUUID
		s.Mu.RUnlock()
		WriteJSON(w, http.StatusOK, map[string]any{"Subject": puuid, "BeginIndex": 0, "EndIndex": 0, "Total": 0, "History": []any{}})
		return "GET /match-history/v1/history/{puuid}", "Valorant PD", true

	case strings.HasPrefix(p, "/playerPref/v3/"):
		WriteJSON(w, http.StatusOK, map[string]any{"data": ""})
		return "GET /playerPref/v3/", "Valorant PD", true

	default:
		return "", "", false
	}
}
