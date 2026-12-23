package routes

import (
	"net/http"
	"strings"
	"time"

	"nihon/backend/Valorant/catalog"
	"nihon/backend/Valorant/state"
)

func BuildClientConfig(region string) map[string]any {
	return map[string]any{
		"chat.affinities": map[string]any{
			"eu1": "127.0.0.1",
			"eu":  "127.0.0.1",
		},
		"chat.host":                       "127.0.0.1",
		"chat.port":                       5223,
		"chat.use_tls":                    true,
		"chat.allow_bad_cert.enabled":     true,
		"presence.high_priority_delay_ms": 3000,
		"presence.low_priority_delay_ms":  30000,
		"entitlements.enabled":            true,
		"entitlements.url":                "https://entitlements.auth.riotgames.com/api/token/v1",
		"player-preferences.url":          "https://playerpreferences.riotgames.com/playerPref/v3",
		"rso.auth.url":                    "https://auth.riotgames.com",
		"rms.affinities": map[string]any{
			"eu": "wss://127.0.0.1:8888",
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

func handleAuthAndConfig(s *state.State, w http.ResponseWriter, r *http.Request, p string) (string, string, bool) {
	switch {
	case p == "/userinfo":
		s.Mu.RLock()
		puuid, gn, tl, locale := s.PUUID, s.GameName, s.TagLine, s.Locale
		s.Mu.RUnlock()
		state.WriteJSON(w, http.StatusOK, map[string]any{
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

	case strings.HasPrefix(p, "/api/v1/config/"):
		s.Mu.RLock()
		reg := s.Region
		s.Mu.RUnlock()
		state.WriteJSON(w, http.StatusOK, BuildClientConfig(reg))
		return "GET /api/v1/config/player", "Valorant Config", true

	case strings.HasPrefix(p, "/v1/config/"):
		state.WriteJSON(w, http.StatusOK, map[string]any{
			"LastApplication": time.Now().UTC().Format(time.RFC3339),
			"Collapsed": map[string]any{
				"ARES_MOC_ENABLED":                           "true",
				"CLIENT.ICONS.ENABLED":                       "true",
				"CLIENT_LEADERBOARDS_ENABLED":                "true",
				"GAME_ALLOW_CONSOLE":                         "true",
				"GAME_ALLOW_DEVELOPER_MENU":                  "true",
				"GAME_DISABLED_DEATHMATCH_WEAPONS":           "",
				"GAME_DISABLED_SKINS_WEAPONS":                "false",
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
				"friends.enabled":                            "true",
				"collection.characters.enabled":              "true",
				"collection.playercards.enabled":             "true",
				"collection.playertitles.enabled":            "true",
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
				"patchnotes.enabled":                         "true",
				"NEWS_ENABLED":                               "true",
				"contracts.enabled":                          "true",
			},
		})
		return "GET /v1/config/eu", "Valorant Shared", true

	case p == "/v1/content", p == "/content-service/v2/content", p == "/content-service/v3/content":
		now := time.Now().UTC()
		s.Mu.RLock()
		ver := s.Version
		s.Mu.RUnlock()
		state.WriteJSON(w, http.StatusOK, map[string]any{
			"Version":     ver,
			"DisabledIDs": []any{},
			"Seasons": []map[string]any{
				{
					"ID":        catalog.ActiveEpisodeID,
					"Name":      "EPISODE 1",
					"Type":      "episode",
					"StartTime": now.Add(-30 * 24 * time.Hour).Format(time.RFC3339),
					"EndTime":   now.Add(180 * 24 * time.Hour).Format(time.RFC3339),
					"IsActive":  true,
				},
				{
					"ID":        catalog.ActiveSeasonID,
					"Name":      "ACT 2",
					"Type":      "act",
					"StartTime": now.Add(-15 * 24 * time.Hour).Format(time.RFC3339),
					"EndTime":   now.Add(60 * 24 * time.Hour).Format(time.RFC3339),
					"IsActive":  true,
				},
			},
			"Events": []any{},
		})
		return "GET /content-service/v3/content", "Valorant Shared", true

	case strings.HasPrefix(p, "/login-queue/"):
		state.WriteJSON(w, http.StatusOK, map[string]any{
			"token": s.AccessToken(),
		})
		return "POST /login-queue/v2/login", "Valorant LoginQueue", true

	case strings.HasPrefix(p, "/session/v1/sessions/"), strings.HasPrefix(p, "/session/v2/sessions/"):
		s.Mu.RLock()
		puuid, ver := s.PUUID, s.Version
		s.Mu.RUnlock()
		now := time.Now().UTC()
		state.WriteJSON(w, http.StatusOK, map[string]any{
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
	}
	return "", "", false
}
