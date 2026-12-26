package responses

import (
	"encoding/json"
	"net/http"
	"strings"
	"time"

	"nihon/backend/Fortnite/profile"
)

type discoveryMnemonic struct {
	Mnemonic    string
	Title       string
	Tagline     string
	Description string
	Playlist    string
	MaxPlayers  int
	MaxTeamSize int
	Category    string
}

var builtinMnemonics = []discoveryMnemonic{
	{
		Mnemonic:    "playlist_defaultsolo",
		Title:       "Battle Royale - Solo",
		Tagline:     "100 players. One victor. Classic Battle Royale on Nihon.",
		Description: "Drop in solo, gather loot, build, and be the last player standing.",
		Playlist:    "Playlist_DefaultSolo",
		MaxPlayers:  100,
		MaxTeamSize: 1,
		Category:    "Battle Royale",
	},
	{
		Mnemonic:    "playlist_defaultduo",
		Title:       "Battle Royale - Duos",
		Tagline:     "Team up with a partner in Battle Royale.",
		Description: "Two-player squads battle to be the last duo standing.",
		Playlist:    "Playlist_DefaultDuo",
		MaxPlayers:  100,
		MaxTeamSize: 2,
		Category:    "Battle Royale",
	},
	{
		Mnemonic:    "playlist_trios",
		Title:       "Battle Royale - Trios",
		Tagline:     "Three-player squads in Battle Royale.",
		Description: "Drop in with two friends and claim Victory Royale.",
		Playlist:    "Playlist_Trios",
		MaxPlayers:  99,
		MaxTeamSize: 3,
		Category:    "Battle Royale",
	},
	{
		Mnemonic:    "playlist_defaultsquad",
		Title:       "Battle Royale - Squads",
		Tagline:     "Four-player squads in Battle Royale.",
		Description: "Squad up with up to 4 players in classic Battle Royale.",
		Playlist:    "Playlist_DefaultSquad",
		MaxPlayers:  100,
		MaxTeamSize: 4,
		Category:    "Battle Royale",
	},
	{
		Mnemonic:    "playlist_nobuildbr_solo",
		Title:       "Zero Build - Solo",
		Tagline:     "All action, no building. Solo Zero Build.",
		Description: "Battle Royale without building, featuring Overshield.",
		Playlist:    "Playlist_NoBuildBR_Solo",
		MaxPlayers:  100,
		MaxTeamSize: 1,
		Category:    "Zero Build",
	},
	{
		Mnemonic:    "playlist_nobuildbr_duo",
		Title:       "Zero Build - Duos",
		Tagline:     "All action, no building. Duos Zero Build.",
		Description: "Team up for Zero Build Battle Royale.",
		Playlist:    "Playlist_NoBuildBR_Duo",
		MaxPlayers:  100,
		MaxTeamSize: 2,
		Category:    "Zero Build",
	},
	{
		Mnemonic:    "playlist_nobuildbr_trio",
		Title:       "Zero Build - Trios",
		Tagline:     "All action, no building. Trios Zero Build.",
		Description: "Three-player Zero Build Battle Royale.",
		Playlist:    "Playlist_NoBuildBR_Trio",
		MaxPlayers:  99,
		MaxTeamSize: 3,
		Category:    "Zero Build",
	},
	{
		Mnemonic:    "playlist_nobuildbr_squad",
		Title:       "Zero Build - Squads",
		Tagline:     "All action, no building. Squads Zero Build.",
		Description: "Four-player Zero Build Battle Royale.",
		Playlist:    "Playlist_NoBuildBR_Squad",
		MaxPlayers:  100,
		MaxTeamSize: 4,
		Category:    "Zero Build",
	},
	{
		Mnemonic:    "playlist_habanero_solo",
		Title:       "Ranked Battle Royale - Solo",
		Tagline:     "Climb the Ranked divisions on Nihon.",
		Description: "Competitive Ranked Battle Royale Solo.",
		Playlist:    "Playlist_ShowdownAlt_Solo",
		MaxPlayers:  100,
		MaxTeamSize: 1,
		Category:    "Competitive",
	},
	{
		Mnemonic:    "playlist_showdownalt_solo",
		Title:       "Arena Solo",
		Tagline:     "Competitive Arena with Siphon.",
		Description: "Test your skills in Arena Solo.",
		Playlist:    "Playlist_ShowdownAlt_Solo",
		MaxPlayers:  100,
		MaxTeamSize: 1,
		Category:    "Competitive",
	},
	{
		Mnemonic:    "playlist_playgroundv2",
		Title:       "Creative",
		Tagline:     "Build, explore, and play custom islands.",
		Description: "Create your own Fortnite experiences on Nihon.",
		Playlist:    "Playlist_PlaygroundV2",
		MaxPlayers:  16,
		MaxTeamSize: 16,
		Category:    "Creative",
	},
	{
		Mnemonic:    "set_br_playlists",
		Title:       "Battle Royale",
		Tagline:     "Classic Fortnite Battle Royale.",
		Description: "Choose Solo, Duos, Trios, or Squads.",
		Playlist:    "Playlist_DefaultSolo",
		MaxPlayers:  100,
		MaxTeamSize: 4,
		Category:    "Battle Royale",
	},
	{
		Mnemonic:    "set_nobuild_playlists",
		Title:       "Zero Build - Battle Royale",
		Tagline:     "Zero Build Battle Royale.",
		Description: "Choose Solo, Duos, Trios, or Squads without building.",
		Playlist:    "Playlist_NoBuildBR_Solo",
		MaxPlayers:  100,
		MaxTeamSize: 4,
		Category:    "Zero Build",
	},
}

func buildMnemonicObject(s *profile.Store, m discoveryMnemonic) map[string]any {
	img := "http://" + s.BoundAddr() + "/__nihon/nihon_image.png"
	linkType := "valkyrie:application"
	if strings.HasPrefix(m.Mnemonic, "set_") {
		linkType = "ModeSet"
	} else if strings.HasPrefix(m.Mnemonic, "playlist_") {
		linkType = "BR:Playlist"
	}

	meta := map[string]any{
		"image_url":          img,
		"image_urls":         map[string]any{"url_s": img, "url_m": img, "url": img},
		"title":              m.Title,
		"locale":             "en",
		"tagline":            m.Tagline,
		"introduction":       m.Description,
		"matchmaking": map[string]any{
			"override_playlist": m.Playlist,
			"maxPlayers":        m.MaxPlayers,
			"maxTeamSize":       m.MaxTeamSize,
			"bAllowJoinInProgress": false,
		},
		"generated_image_urls": map[string]any{"url_s": img, "url_m": img, "url": img},
		"supportCode":        "Nihon",
	}

	if m.Mnemonic == "set_br_playlists" {
		meta["sub_link_codes"] = []string{"playlist_defaultsolo", "playlist_defaultduo", "playlist_trios", "playlist_defaultsquad"}
	} else if m.Mnemonic == "set_nobuild_playlists" {
		meta["sub_link_codes"] = []string{"playlist_nobuildbr_solo", "playlist_nobuildbr_duo", "playlist_nobuildbr_trio", "playlist_nobuildbr_squad"}
	}

	return map[string]any{
		"namespace":      "fn",
		"accountId":      "epic",
		"creatorName":    "Epic",
		"mnemonic":       m.Mnemonic,
		"linkType":       linkType,
		"metadata":       meta,
		"version":        95,
		"active":         true,
		"disabled":       false,
		"created":        "2024-01-01T00:00:00.000Z",
		"published":      "2024-01-01T00:00:00.000Z",
		"descriptionTags": []string{m.Category, "Nihon"},
		"moderationStatus": "Approved",
		"lastActivatedDate": profile.NowISO(),
		"discoveryIntent": "PUBLIC",
	}
}

func findMnemonic(code string) discoveryMnemonic {
	low := strings.ToLower(strings.TrimSpace(code))
	for _, m := range builtinMnemonics {
		if strings.ToLower(m.Mnemonic) == low {
			return m
		}
	}
	return discoveryMnemonic{
		Mnemonic:    code,
		Title:       "Nihon Island (" + code + ")",
		Tagline:     "Custom Nihon Discovery Island",
		Description: "Playable on Nihon Fortnite Backend",
		Playlist:    "Playlist_DefaultSolo",
		MaxPlayers:  100,
		MaxTeamSize: 1,
		Category:    "Creative",
	}
}

// POST /fortnite/api/discovery/accessToken/{branch}
func HandleDiscoveryAccessToken(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	now := time.Now().UTC()
	tok := profile.MakeJWT(map[string]any{
		"sub":   s.DefaultAccID,
		"scope": "discovery",
		"iat":   now.Unix(),
		"exp":   now.Add(4 * time.Hour).Unix(),
	})
	WriteJSON(w, http.StatusOK, map[string]any{
		"token": tok,
	})
}

// POST /api/v1/discovery/surface/{accountId}
func HandleDiscoverySurfaceV1(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	makeResults := func(codes ...string) []map[string]any {
		out := make([]map[string]any, 0, len(codes))
		for _, c := range codes {
			out = append(out, map[string]any{
				"lastVisited": nil,
				"linkCode":    c,
				"isFavorite":  false,
				"globalCCU":   100,
			})
		}
		return out
	}

	WriteJSON(w, http.StatusOK, map[string]any{
		"Panels": []map[string]any{
			{
				"PanelName": "ByEpicNoBigBattle6Col",
				"Pages": []map[string]any{
					{
						"results": makeResults("set_br_playlists", "set_nobuild_playlists", "playlist_defaultsolo", "playlist_defaultduo", "playlist_defaultsquad", "playlist_playgroundv2"),
						"hasMore": false,
					},
				},
			},
			{
				"PanelName": "NihonFeatured",
				"Pages": []map[string]any{
					{
						"results": makeResults("playlist_defaultsolo", "playlist_nobuildbr_solo", "playlist_habanero_solo", "playlist_showdownalt_solo"),
						"hasMore": false,
					},
				},
			},
		},
		"TestCohorts": []string{"NihonDiscoveryV1"},
		"ModeSets":    map[string]any{},
	})
}

// POST /api/v2/discovery/surface/{surfaceName}
func HandleDiscoverySurfaceV2(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	makeResults := func(codes ...string) []map[string]any {
		out := make([]map[string]any, 0, len(codes))
		for _, c := range codes {
			out = append(out, map[string]any{
				"lastVisited": nil,
				"linkCode":    c,
				"isFavorite":  false,
				"globalCCU":   120,
				"lockStatus":  "UNLOCKED",
				"lockStatusReason": "NONE",
			})
		}
		return out
	}

	WriteJSON(w, http.StatusOK, map[string]any{
		"testVariantName": "Nihon",
		"testName":        "nihon_discovery_v2",
		"panels": []map[string]any{
			{
				"panelName":        "ByEpicWoven",
				"panelDisplayName": "By Epic",
				"featureTags":      []string{"col:6"},
				"firstPage": map[string]any{
					"results": makeResults("set_br_playlists", "set_nobuild_playlists", "playlist_defaultsolo", "playlist_defaultduo", "playlist_trios", "playlist_defaultsquad"),
					"hasMore": false,
					"panelTargetName": nil,
				},
				"panelType": "AnalyticsList",
				"playHistoryType": nil,
			},
			{
				"panelName":        "NihonCompetitive",
				"panelDisplayName": "Competitive & Creative",
				"featureTags":      []string{"col:4"},
				"firstPage": map[string]any{
					"results": makeResults("playlist_habanero_solo", "playlist_showdownalt_solo", "playlist_nobuildbr_solo", "playlist_playgroundv2"),
					"hasMore": false,
					"panelTargetName": nil,
				},
				"panelType": "AnalyticsList",
				"playHistoryType": nil,
			},
		},
	})
}

// GET/POST /links/api/fn/mnemonic & /links/api/fn/mnemonic/{mnemonic} & /related
func HandleLinksMnemonic(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	p := r.URL.Path
	if r.Method == http.MethodPost && (p == "/links/api/fn/mnemonic" || strings.HasSuffix(p, "/mnemonic")) {
		var req []map[string]any
		_ = json.NewDecoder(r.Body).Decode(&req)
		out := make([]map[string]any, 0, len(req))
		for _, item := range req {
			if code, ok := item["mnemonic"].(string); ok && code != "" {
				out = append(out, buildMnemonicObject(s, findMnemonic(code)))
			}
		}
		if len(out) == 0 {
			for _, m := range builtinMnemonics {
				out = append(out, buildMnemonicObject(s, m))
			}
		}
		WriteJSON(w, http.StatusOK, out)
		return
	}

	rest := strings.TrimPrefix(p, "/links/api/fn/mnemonic/")
	if strings.HasSuffix(rest, "/related") {
		code := strings.TrimSuffix(rest, "/related")
		parent := buildMnemonicObject(s, findMnemonic(code))
		links := map[string]any{}
		for _, m := range builtinMnemonics {
			links[m.Mnemonic] = buildMnemonicObject(s, m)
		}
		WriteJSON(w, http.StatusOK, map[string]any{
			"parentLinks": []any{parent},
			"links":       links,
		})
		return
	}

	if rest == "" || rest == "/links/api/fn/mnemonic" {
		out := make([]map[string]any, 0, len(builtinMnemonics))
		for _, m := range builtinMnemonics {
			out = append(out, buildMnemonicObject(s, m))
		}
		WriteJSON(w, http.StatusOK, out)
		return
	}

	code := strings.SplitN(rest, "/", 2)[0]
	WriteJSON(w, http.StatusOK, buildMnemonicObject(s, findMnemonic(code)))
}

// GET/POST /api/v1/links/favorites/{accountId} & /history/{accountId} & /lock-status/{accountId}/check
func HandleLinksUser(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	p := r.URL.Path
	if strings.Contains(p, "/lock-status/") {
		var body struct {
			LinkCodes []string `json:"linkCodes"`
		}
		_ = json.NewDecoder(r.Body).Decode(&body)
		results := make([]map[string]any, 0, len(body.LinkCodes))
		for _, code := range body.LinkCodes {
			results = append(results, map[string]any{
				"linkCode":   code,
				"lockStatus": "UNLOCKED",
				"lockStatusReason": "NONE",
				"isVisible":  true,
			})
		}
		WriteJSON(w, http.StatusOK, map[string]any{
			"results": results,
			"hasMore": false,
		})
		return
	}

	s.Mu.RLock()
	acc := s.Accounts[s.DefaultAccID]
	favs := []string{}
	if acc != nil {
		favs = acc.FavoriteIslands
	}
	s.Mu.RUnlock()

	results := make([]map[string]any, 0, len(favs))
	for _, code := range favs {
		results = append(results, map[string]any{
			"linkCode": code,
			"lastVisited": profile.NowISO(),
			"sortDate":    profile.NowISO(),
		})
	}
	WriteJSON(w, http.StatusOK, map[string]any{
		"results": results,
		"hasMore": false,
	})
}
