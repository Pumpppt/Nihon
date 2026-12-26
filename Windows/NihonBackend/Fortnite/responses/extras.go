package responses

import (
	"encoding/json"
	"net/http"
	"strings"

	"nihon/backend/Fortnite/config"
	"nihon/backend/Fortnite/profile"
)

// GET /fortnite/api/version
func HandleFortniteVersion(w http.ResponseWriter, r *http.Request) {
	bi := ParseBuildInfo(r)
	WriteJSON(w, http.StatusOK, map[string]any{
		"app":                "fortnite",
		"serverDate":         profile.NowISO(),
		"overridePropertiesVersion": "unknown",
		"cln":                bi.CL,
		"build":              bi.Build,
		"moduleName":         "Fortnite-Core",
		"buildDate":          "2024-01-01T00:00:00.000Z",
		"version":            bi.Build,
		"branch":             "++Fortnite+Release-" + bi.Build,
		"modules":            map[string]any{},
	})
}

// GET /launcher/api/public/distributionpoints
func HandleDistributionPoints(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	base := "http://" + s.BoundAddr() + "/"
	WriteJSON(w, http.StatusOK, map[string]any{
		"distributions": []string{
			base,
			"https://download.epicgames.com/",
			"https://epicgames-download1.akamaized.net/",
			"https://fastly-download.epicgames.com/",
		},
	})
}

// GET /launcher/api/public/assets/{platform}/{catalogItemId}/{appName}
func HandleLauncherAssets(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	parts := strings.Split(strings.Trim(r.URL.Path, "/"), "/")
	platform, catalogID, appName := "Windows", "4fe75bbc5a674f4f9b356b5c90567da5", "Fortnite"
	if len(parts) >= 7 {
		platform = parts[4]
		catalogID = parts[5]
		appName = parts[6]
	}
	label := r.URL.Query().Get("label")
	if label == "" {
		label = "Live"
	}
	WriteJSON(w, http.StatusOK, map[string]any{
		"appName":       appName,
		"labelName":     label + "-" + platform,
		"buildVersion":  "Nihon",
		"catalogItemId": catalogID,
		"expires":       "9999-12-31T23:59:59.999Z",
		"items": map[string]any{
			"MANIFEST": map[string]any{
				"signature":               "Nihon",
				"distribution":            "http://" + s.BoundAddr() + "/",
				"path":                    "Builds/Fortnite/Content/CloudDir/Nihon.manifest",
				"additionalDistributions": []any{},
			},
		},
		"assetId": appName,
	})
}

// GET /Builds/Fortnite/Content/CloudDir/...
func HandleCloudDir(w http.ResponseWriter, r *http.Request) {
	p := r.URL.Path
	switch {
	case strings.HasSuffix(p, ".ini"):
		w.Header().Set("Content-Type", "text/plain")
		w.WriteHeader(http.StatusOK)
		_, _ = w.Write([]byte("[OnlineSubsystemMcp]\r\n"))
	case strings.HasSuffix(p, ".manifest"):
		w.Header().Set("Content-Type", "application/octet-stream")
		w.WriteHeader(http.StatusOK)
		_, _ = w.Write([]byte{})
	default:
		w.Header().Set("Content-Type", "application/octet-stream")
		w.WriteHeader(http.StatusOK)
	}
}

// GET /content-controls/{accountId} & /verify-pin & /rules/namespaces/fn
func HandleContentControls(w http.ResponseWriter, r *http.Request) {
	p := r.URL.Path
	if strings.HasSuffix(p, "/verify-pin") {
		WriteJSON(w, http.StatusOK, map[string]any{
			"data": map[string]any{"pinCorrect": true},
		})
		return
	}
	if strings.Contains(p, "/rules/") {
		w.WriteHeader(http.StatusNoContent)
		return
	}
	parts := strings.Split(strings.Trim(p, "/"), "/")
	aid := config.DefaultAccountID
	if len(parts) >= 2 {
		aid = parts[1]
	}
	WriteJSON(w, http.StatusOK, map[string]any{
		"data": map[string]any{
			"ageGate":               0,
			"controlsEnabled":       false,
			"maxEpicProfilePrivacy": "none",
			"principalId":           aid,
		},
	})
}

// GET /api/quest/v3/{deploymentId}/progress/account/{accountId}
func HandleQuestV3(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	bi := ParseBuildInfo(r)
	s.Mu.Lock()
	acc := s.DefaultAccountLocked()
	lvl := acc.Level
	xp := acc.XP
	s.Mu.Unlock()

	WriteJSON(w, http.StatusOK, map[string]any{
		"accountXp": map[string]any{
			"seasonNumber": bi.Season,
			"level":        lvl,
			"xp":           xp,
		},
		"quests": []any{},
		"goals":  []any{},
	})
}

// /api/v1/namespace/fn/worlds/... (LEGO Fortnite / Juno Worlds)
func HandleLegoWorlds(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	p := r.URL.Path
	s.Mu.Lock()
	acc := s.DefaultAccountLocked()
	aid := acc.AccountID
	s.Mu.Unlock()

	worldObj := map[string]any{
		"world": map[string]any{
			"namespaceId":    "fn",
			"worldId":        "0698808c300847598130d19d9ed15d6d",
			"ownerAccountId": aid,
			"version":        1,
			"metadata": map[string]any{
				"world_name": "Nihon World",
				"game_mode":  "survival",
			},
			"createdAt": profile.NowISO(),
			"updatedAt": profile.NowISO(),
		},
		"permissions": []string{"OWNER"},
	}

	switch {
	case strings.Contains(p, "/accessibleTo/"):
		WriteJSON(w, http.StatusOK, []any{worldObj})
	case strings.HasSuffix(p, "/session"):
		WriteJSON(w, http.StatusOK, map[string]any{
			"sessionId": profile.RandomHex(16),
			"worldId":   "0698808c300847598130d19d9ed15d6d",
		})
	case strings.Contains(p, "/attest/"):
		WriteJSON(w, http.StatusOK, map[string]any{
			"token": profile.MakeJWT(map[string]any{
				"sub":     aid,
				"worldId": "0698808c300847598130d19d9ed15d6d",
			}),
		})
	default:
		WriteJSON(w, http.StatusOK, worldObj["world"])
	}
}

// GET /api/magpie/v2/deployment/{deploymentId}/domain/FN1/account/{accountId}/...
func HandleMagpieInventory(w http.ResponseWriter, r *http.Request) {
	WriteJSON(w, http.StatusOK, map[string]any{
		"items":     []any{},
		"workspace": "default",
	})
}

// /fortnite/api/game/v2/extractablerelics/...
func HandleExtractableRelics(w http.ResponseWriter, r *http.Request) {
	WriteJSON(w, http.StatusOK, map[string]any{
		"catalog": []any{},
		"status":  "OK",
	})
}

// POST /epic/socs/v1/users/{accountId}/settings/query
func HandleSOCSSettings(w http.ResponseWriter, r *http.Request) {
	WriteJSON(w, http.StatusOK, map[string]any{
		"settings": []map[string]any{
			{"id": "v1AccessibilityAllowVoiceDictation", "userOverrides": []any{}, "default": "false"},
			{"id": "v1AccessibilityReadMessagesAloud", "userOverrides": []any{}, "default": "false"},
		},
	})
}

// GET /epic/chat/v1/public/_/users/...
func HandleEpicChat(w http.ResponseWriter, r *http.Request) {
	if strings.Contains(r.URL.Path, "/conversations") {
		WriteJSON(w, http.StatusOK, map[string]any{"conversations": []any{}})
		return
	}
	WriteJSON(w, http.StatusOK, map[string]any{
		"conversations": []any{},
		"unreadCount":   0,
	})
}

// GET /epic/party/internal/v2/users/{accountId}
func HandleEOSPartyV2(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	WriteJSON(w, http.StatusOK, map[string]any{
		"current": []any{},
		"pending": []any{},
		"invites": []any{},
		"pings":   []any{},
	})
}

// POST /auth/v1/turn/credentials
func HandleTurnCredentials(w http.ResponseWriter, r *http.Request) {
	WriteJSON(w, http.StatusOK, map[string]any{
		"uris":     []string{},
		"username": "nihon",
		"password": profile.RandomHex(16),
		"ttl":      86400,
	})
}

// GET /persona/api/public/account/lookup & GET /api/v1/search/{accountId} & GET /api/v1/public/accounts
func HandlePersonaAndSearch(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	p := r.URL.Path
	s.Mu.Lock()
	defer s.Mu.Unlock()

	if p == "/persona/api/public/account/lookup" {
		q := strings.TrimSpace(r.URL.Query().Get("q"))
		acc := s.GetOrCreateAccountLocked("", q)
		WriteJSON(w, http.StatusOK, map[string]any{
			"id":            acc.AccountID,
			"displayName":   acc.DisplayName,
			"externalAuths": map[string]any{},
		})
		return
	}

	if p == "/api/v1/public/accounts" {
		acc := s.DefaultAccountLocked()
		WriteJSON(w, http.StatusOK, []map[string]any{
			{
				"id":          acc.AccountID,
				"displayName": acc.DisplayName,
			},
		})
		return
	}

	// /api/v1/search/{accountId}?prefix=...
	prefix := strings.TrimSpace(r.URL.Query().Get("prefix"))
	out := []map[string]any{}
	for _, acc := range s.Accounts {
		if prefix == "" || strings.HasPrefix(strings.ToLower(acc.DisplayName), strings.ToLower(prefix)) {
			out = append(out, map[string]any{
				"accountId": acc.AccountID,
				"matches": []map[string]any{
					{"value": acc.DisplayName, "platform": "epic"},
				},
				"matchType":    "exact",
				"epicMutuals":  0,
				"sortPosition": 0,
			})
		}
	}
	WriteJSON(w, http.StatusOK, out)
}

// GET /api/v1/players/Fortnite/tokens
func HandlePlayerTokens(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	s.Mu.Lock()
	acc := s.DefaultAccountLocked()
	aid := acc.AccountID
	s.Mu.Unlock()
	WriteJSON(w, http.StatusOK, map[string]any{
		"accounts": []map[string]any{
			{
				"accountId": aid,
				"tokens":    []string{},
			},
		},
	})
}

// Leaderboards (event, cohort, group, global)
func HandleLeaderboards(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	p := r.URL.Path
	if strings.Contains(p, "/cohort/") {
		s.Mu.Lock()
		aid := s.DefaultAccountLocked().AccountID
		s.Mu.Unlock()
		WriteJSON(w, http.StatusOK, map[string]any{
			"accountId":       aid,
			"cohortAccounts":  []string{aid},
			"expiresAt":       "9999-12-31T23:59:59.999Z",
			"playlist":        "playlist_defaultsolo",
		})
		return
	}
	WriteJSON(w, http.StatusOK, map[string]any{
		"gameId":             "Fortnite",
		"eventId":            "nihon_event",
		"eventWindowId":      "nihon_window",
		"page":               0,
		"totalPages":         1,
		"updatedTime":        profile.NowISO(),
		"entries":            []any{},
		"liveSessions":       map[string]any{},
	})
}

// POST /region/check
func HandleRegionCheck(w http.ResponseWriter, r *http.Request) {
	WriteJSON(w, http.StatusOK, map[string]any{
		"continent": map[string]any{"code": "EU"},
		"country":   map[string]any{"iso_code": "GB"},
		"subdivisions": []any{},
	})
}

// GET /api/v1/lfg/Fortnite/users/{accountId}/settings
func HandleLFGSettings(w http.ResponseWriter, r *http.Request) {
	WriteJSON(w, http.StatusOK, map[string]any{
		"lookingForGroup": false,
		"tags":            []any{},
	})
}

// GET /fortnite/api/storefront/v2/gift/check_eligibility/recipient/{recipientId}/offer/{offerId}
func HandleGiftEligibility(w http.ResponseWriter, r *http.Request) {
	WriteJSON(w, http.StatusOK, map[string]any{
		"price": map[string]any{
			"currencyType":    "MtxCurrency",
			"currencySubType": "",
			"regularPrice":    0,
			"finalPrice":      0,
			"basePrice":       0,
		},
		"items": []any{},
	})
}

// GET /fortnite/api/game/v2/homebase/allowed-name-chars
func HandleAllowedNameChars(w http.ResponseWriter, r *http.Request) {
	WriteJSON(w, http.StatusOK, map[string]any{
		"ranges":        []int{48, 57, 65, 90, 97, 122},
		"singlePoints":  []int{32, 45, 46, 95},
		"excludedPoints": []int{},
	})
}

// POST /fortnite/api/game/v2/chat/...
func HandleFortniteChat(w http.ResponseWriter, r *http.Request) {
	WriteJSON(w, http.StatusOK, map[string]any{
		"globalChatRooms": []any{},
		"founderChatRooms": []any{},
	})
}

// GET /api/content/v2/link/{linkId}/cooked-content-package & v4
func HandleCookedContentPackage(w http.ResponseWriter, r *http.Request) {
	WriteJSON(w, http.StatusOK, map[string]any{
		"isEncrypted": false,
		"content":     map[string]any{},
	})
}

// POST /api/v2/discovery/surface/{surface}/page & POST /api/v2/discovery/link-entries
func HandleDiscoveryExtra(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	if strings.HasSuffix(r.URL.Path, "/link-entries") {
		var body struct {
			LinkCodes []string `json:"linkCodes"`
		}
		_ = json.NewDecoder(r.Body).Decode(&body)
		entries := make([]map[string]any, 0, len(body.LinkCodes))
		for _, code := range body.LinkCodes {
			entries = append(entries, map[string]any{
				"linkCode":         code,
				"isFavorite":       false,
				"globalCCU":        100,
				"lockStatus":       "UNLOCKED",
				"lockStatusReason": "NONE",
				"isVisible":        true,
			})
		}
		WriteJSON(w, http.StatusOK, map[string]any{"results": entries})
		return
	}
	WriteJSON(w, http.StatusOK, map[string]any{
		"results": []any{},
		"hasMore": false,
	})
}

// POST /epic/matchmaking/v2/{deploymentId}/ticket/join & PUT .../heartbeat & POST /api/verify/match
func HandleEOSMatchmakingV2(w http.ResponseWriter, r *http.Request) {
	p := r.URL.Path
	switch {
	case p == "/api/verify/match":
		var req map[string]any
		_ = json.NewDecoder(r.Body).Decode(&req)
		WriteJSON(w, http.StatusOK, map[string]any{
			"account_id": req["account_id"],
			"data":       req["data"],
			"allow":      true,
		})
	case strings.HasSuffix(p, "/heartbeat"):
		WriteJSON(w, http.StatusOK, map[string]any{
			"ticketState":         "MATCHMAKING",
			"terminalStateDetail": nil,
		})
	default:
		tid := r.URL.Query().Get("ticketId")
		if tid == "" {
			tid = profile.RandomHex(16)
		}
		WriteJSON(w, http.StatusOK, map[string]any{
			"ticketId": tid,
		})
	}
}

// Dedicated Fortnite sub-pages: spark-tracks, radio-stations, seasonpasses, eventscreens
func HandleContentSubPage(w http.ResponseWriter, r *http.Request) {
	p := r.URL.Path
	now := profile.NowISO()
	switch {
	case strings.HasSuffix(p, "/spark-tracks"):
		WriteJSON(w, http.StatusOK, map[string]any{
			"_title":       "spark-tracks",
			"_activeDate":  now,
			"lastModified": now,
			"_locale":      "en-US",
		})
	case strings.HasSuffix(p, "/radio-stations"):
		WriteJSON(w, http.StatusOK, map[string]any{
			"_title":       "radio-stations",
			"_activeDate":  now,
			"lastModified": now,
			"_locale":      "en-US",
			"radioStationList": map[string]any{
				"_type":    "RadioStationList",
				"stations": []any{},
			},
		})
	case strings.HasSuffix(p, "/seasonpasses"):
		WriteJSON(w, http.StatusOK, map[string]any{
			"_title":       "seasonpasses",
			"_activeDate":  now,
			"lastModified": now,
			"_locale":      "en-US",
			"passes":       []any{},
		})
	default:
		WriteJSON(w, http.StatusOK, map[string]any{
			"_title":       "fortnite-game-subpage",
			"_activeDate":  now,
			"lastModified": now,
			"_locale":      "en-US",
		})
	}
}

// /v1/epic-settings/public/users/{accountId}/values (Fortnite)
func HandleEpicSettings(w http.ResponseWriter, r *http.Request) {
	if r.Method == http.MethodOptions {
		w.WriteHeader(http.StatusNoContent)
		return
	}
	WriteJSON(w, http.StatusOK, map[string]any{
		"response": map[string]any{
			"settings": []any{},
		},
		"meta": map[string]any{
			"requestId": profile.RandomHex(16),
			"timestamp": profile.NowISO(),
		},
	})
}

// GET /mesh/Fortnite/.../metadata & /salesEvent/... & /gameRating/... & /app_installation/status
func HandleMiscFortniteEndpoints(w http.ResponseWriter, r *http.Request) {
	p := r.URL.Path
	switch {
	case p == "/app_installation/status":
		WriteJSON(w, http.StatusOK, map[string]any{"status": "INSTALLED"})
	case strings.HasPrefix(p, "/mesh/Fortnite/"):
		WriteJSON(w, http.StatusOK, map[string]any{"SpecialEventScriptMeshActorData": map[string]any{}})
	case strings.HasPrefix(p, "/api/v1/installation/installations"), strings.HasPrefix(p, "/api/v1/installation/operations"):
		w.WriteHeader(http.StatusNotModified)
	case strings.HasPrefix(p, "/salesEvent/"), strings.HasPrefix(p, "/gameRating/"):
		WriteJSON(w, http.StatusOK, map[string]any{})
	default:
		WriteJSON(w, http.StatusOK, map[string]any{})
	}
}
