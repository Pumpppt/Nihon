package responses

import (
	"crypto/sha1"
	"crypto/sha256"
	"encoding/base64"
	"encoding/hex"
	"fmt"
	"io"
	"net/http"
	"strings"
	"time"

	"nihon/backend/Fortnite/profile"
)

// GET /content/api/pages/fortnite-game
func HandleContentPages(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	bi := ParseBuildInfo(r)
	addr := s.BoundAddr()
	newsImg := "http://" + addr + "/__nihon/nihon_image.png"
	now := profile.NowISO()

	WriteJSON(w, http.StatusOK, map[string]any{
		"_title":          "Fortnite Game",
		"_activeDate":     now,
		"lastModified":    now,
		"_locale":         "en-US",
		"_templateName":   "FortniteGame",
		"jcr:isCheckedOut": true,
		"jcr:baseVersion": "a7ca237317f1e7883b3279-c38f-4aa7-a325-e099e4bf71e5",

		"battleroyalenews": map[string]any{
			"news": map[string]any{
				"_type": "Battle Royale News",
				"motds": []map[string]any{
					{
						"entryType":         "Website",
						"image":             newsImg,
						"tileImage":         newsImg,
						"videoMute":         false,
						"hidden":            false,
						"tabTitleOverride":  "Nihon Fortnite",
						"_type":             "CommonUI Simple Message MOTD",
						"title":             "Welcome to Nihon",
						"body":              "Unified private server backend for Fortnite, Rocket League, and Valorant. Full Locker, MME Matchmaking, Discovery, and Auth Epic v2 active.",
						"videoLoop":         false,
						"videoStreamingEnabled": false,
						"sortingPriority":   0,
						"id":                "nihon-motd-1",
						"videoAutoplay":     false,
						"videoFullscreen":   false,
						"spotlight":         false,
						"websiteURL":        "http://" + addr + "/dashboard",
						"websiteButtonText": "Open Dashboard",
					},
					{
						"entryType":         "Text",
						"image":             newsImg,
						"tileImage":         newsImg,
						"hidden":            false,
						"tabTitleOverride":  "Matchmaking Ready",
						"_type":             "CommonUI Simple Message MOTD",
						"title":             "Nihon MME Live",
						"body":              fmt.Sprintf("Matchmaking Engine is routing to %s:%d. Pick any mode in Discovery and press Play!", s.GameserverIP, s.GameserverPort),
						"sortingPriority":   1,
						"id":                "nihon-motd-2",
						"spotlight":         false,
					},
				},
				"messages": []map[string]any{
					{
						"image":     newsImg,
						"hidden":    false,
						"_type":     "CommonUI Simple Message Base",
						"title":     "Welcome to Nihon",
						"body":      "Full Golang Fortnite backend with MME, Discovery, News, Locker, and Auth Epic v2.",
						"spotlight": false,
					},
				},
			},
			"_title":       "battleroyalenews",
			"header":       "",
			"style":        "None",
			"_activeDate":  now,
			"lastModified": now,
			"_locale":      "en-US",
		},

		"battleroyalenewsv2": map[string]any{
			"news": map[string]any{
				"_type": "Battle Royale News v2",
				"motds": []map[string]any{
					{
						"entryType":             "Text",
						"image":                 newsImg,
						"tileImage":             newsImg,
						"videoMute":             false,
						"hidden":                false,
						"tabTitleOverride":      "Nihon",
						"_type":                 "CommonUI Simple Message MOTD",
						"title":                 "Nihon Fortnite Backend",
						"body":                  "Welcome to Nihon! All Locker cosmetics, Discovery playlists, News, and MME Matchmaking are online.",
						"videoLoop":             false,
						"videoStreamingEnabled": false,
						"sortingPriority":       0,
						"id":                    "nihon-motd-v2-1",
						"videoAutoplay":         false,
						"videoFullscreen":       false,
						"spotlight":             false,
					},
				},
			},
			"_title":       "battleroyalenewsv2",
			"_activeDate":  now,
			"lastModified": now,
			"_locale":      "en-US",
		},

		"emergencynotice": map[string]any{
			"news": map[string]any{
				"_type": "Battle Royale News",
				"messages": []map[string]any{
					{
						"hidden":    false,
						"_type":     "CommonUI Simple Message Base",
						"subgame":   "br",
						"title":     "Nihon Private Server",
						"body":      "Connected to local Nihon Golang backend.",
						"spotlight": true,
					},
				},
			},
			"_title":       "emergencynotice",
			"_activeDate":  now,
			"lastModified": now,
			"_locale":      "en-US",
		},

		"emergencynoticev2": map[string]any{
			"emergencynotices": map[string]any{
				"_type": "Emergency Notices",
				"emergencynotices": []map[string]any{
					{
						"hidden":    false,
						"_type":     "CommonUI Emergency Notice Base",
						"title":     "Nihon Private Server",
						"body":      "Connected to local Nihon Golang backend.",
						"gamemodes": []string{},
					},
				},
			},
			"_title":       "emergencynoticev2",
			"_activeDate":  now,
			"lastModified": now,
			"_locale":      "en-US",
		},

		"dynamicbackgrounds": map[string]any{
			"backgrounds": map[string]any{
				"backgrounds": []map[string]any{
					{
						"stage":           bi.LobbyStage,
						"_type":           "DynamicBackground",
						"key":             "lobby",
						"backgroundimage": newsImg,
					},
					{
						"stage":           bi.LobbyStage,
						"_type":           "DynamicBackground",
						"key":             "vault",
						"backgroundimage": newsImg,
					},
				},
				"_type": "DynamicBackgroundList",
			},
			"_title":       "dynamicbackgrounds",
			"_activeDate":  now,
			"lastModified": now,
			"_locale":      "en-US",
		},

		"lobby": map[string]any{
			"backgroundimage": newsImg,
			"stage":           bi.LobbyStage,
			"_title":          "lobby",
			"_activeDate":     now,
			"lastModified":    now,
			"_locale":         "en-US",
		},

		"subgameinfo": map[string]any{
			"battleroyale": map[string]any{
				"image":       newsImg,
				"color":       "1b2e4b",
				"_type":       "Subgame Info",
				"description": "100 Player PvP Battle Royale on Nihon",
				"subgame":     "battleroyale",
				"standardMessageLine2": "",
				"title":       "Battle Royale",
				"standardMessageLine1": "",
			},
			"creative": map[string]any{
				"image":       newsImg,
				"color":       "13a7f5",
				"_type":       "Subgame Info",
				"description": "Your Island. Your Friends. Your Rules.",
				"subgame":     "creative",
				"title":       "Creative",
			},
			"savetheworld": map[string]any{
				"image":       newsImg,
				"color":       "7615e9",
				"_type":       "Subgame Info",
				"description": "Cooperative PvE Campaign",
				"subgame":     "savetheworld",
				"title":       "Save The World",
			},
			"_title":       "SubgameInfo",
			"_activeDate":  now,
			"lastModified": now,
			"_locale":      "en-US",
		},

		"playlistinformation": map[string]any{
			"frontend_matchmaking_header_style": "None",
			"playlist_info": map[string]any{
				"_type": "Playlist Information",
				"playlists": []map[string]any{
					{"image": newsImg, "playlist_name": "Playlist_DefaultSolo", "hidden": false, "_type": "FortPlaylistInfo", "display_name": "Solo"},
					{"image": newsImg, "playlist_name": "Playlist_DefaultDuo", "hidden": false, "_type": "FortPlaylistInfo", "display_name": "Duos"},
					{"image": newsImg, "playlist_name": "Playlist_Trios", "hidden": false, "_type": "FortPlaylistInfo", "display_name": "Trios"},
					{"image": newsImg, "playlist_name": "Playlist_DefaultSquad", "hidden": false, "_type": "FortPlaylistInfo", "display_name": "Squads"},
					{"image": newsImg, "playlist_name": "Playlist_NoBuildBR_Solo", "hidden": false, "_type": "FortPlaylistInfo", "display_name": "Zero Build - Solo"},
					{"image": newsImg, "playlist_name": "Playlist_NoBuildBR_Duo", "hidden": false, "_type": "FortPlaylistInfo", "display_name": "Zero Build - Duos"},
					{"image": newsImg, "playlist_name": "Playlist_PlaygroundV2", "hidden": false, "_type": "FortPlaylistInfo", "display_name": "Creative"},
					{"image": newsImg, "playlist_name": "Playlist_ShowdownAlt_Solo", "hidden": false, "_type": "FortPlaylistInfo", "display_name": "Arena Solo"},
				},
			},
			"_title":       "playlistinformation",
			"_activeDate":  now,
			"lastModified": now,
			"_locale":      "en-US",
		},

		"shopSections": map[string]any{
			"sectionList": map[string]any{
				"_type": "ShopSectionList",
				"sections": []map[string]any{
					{
						"bSortOffersByOwnership": false,
						"bShowIneligibleOffersIfGiftable": false,
						"bEnableToastNotification": true,
						"background": map[string]any{"stage": "default", "_type": "DynamicBackground", "key": "vault"},
						"_type": "ShopSection",
						"landingPriority": 70,
						"bHidden": false,
						"sectionId": "Featured",
						"bShowTimer": true,
						"sectionDisplayName": "Nihon Featured",
						"bShowIneligibleOffers": true,
					},
					{
						"bSortOffersByOwnership": false,
						"bShowIneligibleOffersIfGiftable": false,
						"bEnableToastNotification": true,
						"background": map[string]any{"stage": "default", "_type": "DynamicBackground", "key": "vault"},
						"_type": "ShopSection",
						"landingPriority": 60,
						"bHidden": false,
						"sectionId": "Daily",
						"bShowTimer": true,
						"sectionDisplayName": "Daily",
						"bShowIneligibleOffers": true,
					},
				},
			},
			"_title":       "shop-sections",
			"_activeDate":  now,
			"lastModified": now,
			"_locale":      "en-US",
		},

		"tournamentinformation": map[string]any{
			"tournament_info": map[string]any{
				"tournaments": []any{},
				"_type":       "Tournaments Info",
			},
			"_title":       "tournamentinformation",
			"_activeDate":  now,
			"lastModified": now,
			"_locale":      "en-US",
		},
	})
}

// POST /api/v1/fortnite-br/surfaces/motd/target & /content-service/api/v1/fortnite-br/surfaces/motd/target
func HandleMOTDTarget(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	addr := s.BoundAddr()
	newsImg := "http://" + addr + "/__nihon/nihon_image.png"
	WriteJSON(w, http.StatusOK, map[string]any{
		"contentType": "collection",
		"contentId":   "motd-default-collection",
		"tcId":        "nihon-motd-tc",
		"contentItems": []map[string]any{
			{
				"contentType": "content-item",
				"contentId":   "nihon-motd-item-1",
				"tcId":        "nihon-motd-1",
				"contentFields": map[string]any{
					"body":            "Welcome to Nihon! Full Fortnite Golang backend with MME, Discovery, News, Locker, and Auth Epic v2.",
					"entryType":       "Text",
					"fullScreenBackground": map[string]any{
						"Image": []map[string]any{
							{"width": 1920, "height": 1080, "url": newsImg},
						},
					},
					"fullScreenBody":  "Welcome to Nihon! All Locker items, Discovery panels, and MME matchmaking are online.",
					"fullScreenTitle": "NIHON FORTNITE",
					"tabTitleOverride": "Nihon",
					"teaserBackground": map[string]any{
						"Image": []map[string]any{
							{"width": 1024, "height": 512, "url": newsImg},
						},
					},
					"teaserTitle":     "Welcome to Nihon",
					"title":           "NIHON FORTNITE",
					"verticalTextLayout": false,
				},
				"contentSchemaName": "MotdTextNewsWithVideo",
			},
		},
	})
}

// GET /fortnite/api/calendar/v1/timeline
func HandleCalendarTimeline(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	bi := ParseBuildInfo(r)
	now := profile.NowISO()
	tomorrow := time.Now().UTC().Add(24 * time.Hour).Format("2006-01-02T00:00:00.000Z")
	end := "9999-01-01T00:00:00.000Z"

	activeEvents := []map[string]any{
		{"eventType": fmt.Sprintf("EventFlag.Season%d", bi.Season), "activeUntil": end, "activeSince": "2020-01-01T00:00:00.000Z"},
		{"eventType": fmt.Sprintf("EventFlag.LobbySeason%d", bi.Season), "activeUntil": end, "activeSince": "2020-01-01T00:00:00.000Z"},
	}

	WriteJSON(w, http.StatusOK, map[string]any{
		"channels": map[string]any{
			"client-matchmaking": map[string]any{
				"states":      []any{},
				"cacheExpire": end,
			},
			"client-events": map[string]any{
				"states": []map[string]any{
					{
						"validFrom":    "2020-01-01T00:00:00.000Z",
						"activeEvents": activeEvents,
						"state": map[string]any{
							"activeStorefronts":        []any{},
							"eventNamedWeights":        map[string]any{},
							"seasonNumber":             bi.Season,
							"seasonTemplateId":         fmt.Sprintf("AthenaSeason:athenaseason%d", bi.Season),
							"matchXpBonusPoints":       0,
							"seasonBegin":              "2020-01-01T00:00:00.000Z",
							"seasonEnd":                end,
							"seasonDisplayedEnd":       end,
							"weeklyStoreEnd":           tomorrow,
							"stwEventStoreEnd":         end,
							"stwWeeklyStoreEnd":        end,
							"sectionStoreEnds":         map[string]any{"Featured": tomorrow, "Daily": tomorrow},
							"dailyStoreEnd":            tomorrow,
						},
					},
				},
				"cacheExpire": end,
			},
			"standalone-store": map[string]any{
				"states": []map[string]any{
					{
						"validFrom":    "2020-01-01T00:00:00.000Z",
						"activeEvents": []any{},
						"state": map[string]any{
							"activePurchaseLimitingEventIds": []any{},
							"storefront":                     map[string]any{},
							"rmtPromotionConfig":             []any{},
							"storeEnd":                       end,
						},
					},
				},
				"cacheExpire": end,
			},
			"featured-islands": map[string]any{
				"states": []map[string]any{
					{
						"validFrom":    "2020-01-01T00:00:00.000Z",
						"activeEvents": []any{},
						"state": map[string]any{
							"islandCodes":   []any{},
							"playlistCuratedContent": map[string]any{},
							"playlistCuratedHub":     map[string]any{},
							"islandTemplates":        []any{},
						},
					},
				},
				"cacheExpire": end,
			},
		},
		"eventsTimeOffsetHrs": 0,
		"cacheIntervalMins":   10,
		"currentTime":         now,
	})
}

// GET /fortnite/api/storefront/v2/catalog
func HandleStorefrontCatalog(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	tomorrow := time.Now().UTC().Add(24 * time.Hour).Format("2006-01-02T00:00:00.000Z")
	makeEntry := func(offerID, templateID, section string, price int, cat string) map[string]any {
		return map[string]any{
			"devName":   offerID,
			"offerId":   offerID,
			"offerType": "StaticPrice",
			"prices": []map[string]any{
				{
					"currencyType":        "MtxCurrency",
					"currencySubType":     "",
					"regularPrice":        price,
					"dynamicRegularPrice": price,
					"finalPrice":          price,
					"saleExpiration":      tomorrow,
					"basePrice":           price,
				},
			},
			"categories": []string{cat},
			"dailyLimit": -1,
			"weeklyLimit": -1,
			"monthlyLimit": -1,
			"refundable": true,
			"appStoreId": []any{},
			"requirements": []map[string]any{
				{
					"requirementType": "DenyOnItemOwnership",
					"requiredId":      templateID,
					"minQuantity":     1,
				},
			},
			"metaInfo": []map[string]any{
				{"key": "SectionId", "value": section},
				{"key": "TileSize", "value": "Normal"},
			},
			"catalogGroup":         "",
			"catalogGroupPriority": 0,
			"sortPriority":         0,
			"title":                "",
			"shortDescription":     "",
			"description":          "",
			"displayAssetPath":     "",
			"itemGrants": []map[string]any{
				{"templateId": templateID, "quantity": 1},
			},
		}
	}

	WriteJSON(w, http.StatusOK, map[string]any{
		"refreshIntervalHrs": 24,
		"dailyPurchaseHrs":   24,
		"expiration":         tomorrow,
		"storefronts": []map[string]any{
			{
				"name": "BRWeeklyStorefront",
				"catalogEntries": []map[string]any{
					makeEntry("nihon_offer_renegade", "AthenaCharacter:CID_028_Athena_Commando_F", "Featured", 1200, "Panel 1"),
					makeEntry("nihon_offer_travis", "AthenaCharacter:CID_703_Athena_Commando_M_Cyclone", "Featured", 1500, "Panel 2"),
					makeEntry("nihon_offer_ikonik", "AthenaCharacter:CID_313_Athena_Commando_M_KpopFashion", "Featured", 2000, "Panel 3"),
				},
			},
			{
				"name": "BRDailyStorefront",
				"catalogEntries": []map[string]any{
					makeEntry("nihon_offer_starwand", "AthenaPickaxe:Pickaxe_ID_294_Candycorn", "Daily", 800, "Daily 1"),
					makeEntry("nihon_offer_scenario", "AthenaDance:EID_KPopDance03", "Daily", 500, "Daily 2"),
					makeEntry("nihon_offer_griddy", "AthenaDance:EID_Griddy", "Daily", 500, "Daily 3"),
				},
			},
		},
	})
}

// GET /fortnite/api/storefront/v2/keychain
func HandleKeychain(w http.ResponseWriter, r *http.Request) {
	WriteJSON(w, http.StatusOK, []string{})
}

var systemCloudstorageFiles = map[string]string{
	"DefaultEngine.ini": strings.Join([]string{
		"[OnlineSubsystemMcp.BaseServiceMcp]",
		"Domain=127.0.0.1:5595",
		"",
		"[/Script/FortniteGame.FortGameInstance]",
		"bEnableDiscovery=true",
		"",
		"[Voice]",
		"bEnabled=false",
	}, "\r\n"),
	"DefaultGame.ini": strings.Join([]string{
		"[/Script/FortniteGame.FortAssetManager]",
		"bUsePrimaryAssetIdForDiscovery=true",
		"",
		"[+AssetHotfix]",
		"; Nihon Fortnite Backend Hotfix",
	}, "\r\n"),
	"DefaultRuntimeOptions.ini": strings.Join([]string{
		"[/Script/FortniteGame.FortRuntimeOptions]",
		"bEnableDiscoverySurface=true",
		"bEnableLockerV4=true",
		"bEnableAthenaMatchmaking=true",
		"bDisablePurchaseConfirmation=false",
		"bEnableNewEmoteWheel=true",
	}, "\r\n"),
}

// GET /fortnite/api/cloudstorage/system & /system/{file} & /system/config
func HandleCloudstorageSystem(w http.ResponseWriter, r *http.Request) {
	p := r.URL.Path
	if p == "/fortnite/api/cloudstorage/system/config" {
		WriteJSON(w, http.StatusOK, map[string]any{
			"lastUpdated": profile.NowISO(),
			"disableV2":   true,
			"isAuthenticated": true,
			"enumerateFilesPath": "/api/cloudstorage/system",
			"enableMigration": false,
			"enableWrites": false,
			"epicAppName": "Live",
			"isEnabled": true,
		})
		return
	}

	if p == "/fortnite/api/cloudstorage/system" {
		out := make([]map[string]any, 0, len(systemCloudstorageFiles))
		for name, content := range systemCloudstorageFiles {
			h1 := sha1.Sum([]byte(content))
			h256 := sha256.Sum256([]byte(content))
			out = append(out, map[string]any{
				"uniqueFilename": name,
				"filename":       name,
				"hash":           hex.EncodeToString(h1[:]),
				"hash256":        hex.EncodeToString(h256[:]),
				"length":         len(content),
				"contentType":    "application/octet-stream",
				"uploaded":       "2024-01-01T00:00:00.000Z",
				"storageType":    "S3",
				"doNotCache":     true,
			})
		}
		WriteJSON(w, http.StatusOK, out)
		return
	}

	name := strings.TrimPrefix(p, "/fortnite/api/cloudstorage/system/")
	if content, ok := systemCloudstorageFiles[name]; ok {
		w.Header().Set("Content-Type", "application/octet-stream")
		w.WriteHeader(http.StatusOK)
		_, _ = w.Write([]byte(content))
		return
	}
	w.WriteHeader(http.StatusNotFound)
}

// GET/PUT /fortnite/api/cloudstorage/user/{accountId} & /user/{accountId}/{file}
func HandleCloudstorageUser(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	rest := strings.TrimPrefix(r.URL.Path, "/fortnite/api/cloudstorage/user/")
	parts := strings.SplitN(rest, "/", 2)
	accountID := parts[0]

	s.Mu.Lock()
	acc := s.GetOrCreateAccountLocked(accountID, "")

	if len(parts) == 1 || parts[1] == "" {
		out := make([]map[string]any, 0, len(acc.UserSettingsBlob))
		for fname, b64 := range acc.UserSettingsBlob {
			raw, _ := base64.StdEncoding.DecodeString(b64)
			h1 := sha1.Sum(raw)
			h256 := sha256.Sum256(raw)
			out = append(out, map[string]any{
				"uniqueFilename": fname,
				"filename":       fname,
				"hash":           hex.EncodeToString(h1[:]),
				"hash256":        hex.EncodeToString(h256[:]),
				"length":         len(raw),
				"contentType":    "application/octet-stream",
				"uploaded":       profile.NowISO(),
				"storageType":    "S3",
				"accountId":      acc.AccountID,
				"doNotCache":     false,
			})
		}
		s.Mu.Unlock()
		WriteJSON(w, http.StatusOK, out)
		return
	}

	fname := parts[1]
	if r.Method == http.MethodPut || r.Method == http.MethodPost {
		raw, _ := io.ReadAll(io.LimitReader(r.Body, 2*1024*1024))
		acc.UserSettingsBlob[fname] = base64.StdEncoding.EncodeToString(raw)
		s.SaveLocked()
		s.Mu.Unlock()
		w.WriteHeader(http.StatusNoContent)
		return
	}

	b64, ok := acc.UserSettingsBlob[fname]
	s.Mu.Unlock()
	if !ok {
		w.WriteHeader(http.StatusNotFound)
		return
	}
	raw, _ := base64.StdEncoding.DecodeString(b64)
	w.Header().Set("Content-Type", "application/octet-stream")
	w.WriteHeader(http.StatusOK)
	_, _ = w.Write(raw)
}
