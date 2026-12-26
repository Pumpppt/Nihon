package responses

import (
	"encoding/json"
	"io"
	"net/http"
	"strconv"
	"strings"

	"nihon/backend/Fortnite/profile"
)

// POST /fortnite/api/game/v2/profile/{accountId}/client/{operation}
// POST /fortnite/api/game/v2/profile/{accountId}/dedicated_server/{operation}
func HandleMCP(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	parts := strings.Split(strings.Trim(r.URL.Path, "/"), "/")
	// Expected: fortnite / api / game / v2 / profile / {accountId} / {client|dedicated_server} / {operation}
	if len(parts) < 8 {
		WriteEpicError(w, http.StatusBadRequest, "errors.com.epicgames.fortnite.invalid_mcp_path", "Invalid MCP path", "fortnite", 12801)
		return
	}
	accountID := parts[5]
	operation := parts[7]
	profileID := r.URL.Query().Get("profileId")
	if profileID == "" {
		profileID = "athena"
	}
	rvn := -1
	if rvnStr := r.URL.Query().Get("rvn"); rvnStr != "" {
		if v, err := strconv.Atoi(rvnStr); err == nil {
			rvn = v
		}
	}
	body, _ := io.ReadAll(io.LimitReader(r.Body, 4*1024*1024))
	bi := ParseBuildInfo(r)

	s.Mu.Lock()
	acc := s.GetOrCreateAccountLocked(accountID, "")
	resp := profile.ApplyMCPOperation(s, acc, profileID, operation, body, rvn, bi.Season)
	s.Mu.Unlock()

	WriteJSON(w, http.StatusOK, resp)
}

// Chapter 5+ Locker v3 & v4 API:
// /api/locker/v3/{deploymentId}/..., /api/locker/v4/{deploymentId}/..., /api/v1/locker/v4/{deploymentId}/...
func HandleLockerV4(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	parts := strings.Split(strings.Trim(r.URL.Path, "/"), "/")
	deploymentID := "62a9473a2dca46b29ccf17577fcf42d7"
	accountID := s.DefaultAccID
	endpoint := ""
	loadoutType := ""
	isV3 := strings.Contains(r.URL.Path, "/locker/v3/")

	for i := 0; i < len(parts); i++ {
		if (parts[i] == "v3" || parts[i] == "v4") && i+1 < len(parts) {
			deploymentID = parts[i+1]
		}
		if parts[i] == "loadout" && i+1 < len(parts) {
			loadoutType = parts[i+1]
		}
		if parts[i] == "account" && i+1 < len(parts) {
			accountID = parts[i+1]
			if i+2 < len(parts) {
				endpoint = strings.Join(parts[i+2:], "/")
			}
			break
		}
	}

	s.Mu.Lock()
	defer s.Mu.Unlock()
	acc := s.GetOrCreateAccountLocked(accountID, "")
	lo := acc.ActiveLoadout()

	if acc.LockerV4Group == nil {
		acc.LockerV4Group = defaultLockerV4Group(acc.AccountID, lo)
	}
	if acc.LockerV4Presets == nil {
		acc.LockerV4Presets = map[string]any{
			"loadoutPresets": []any{},
		}
	}

	if isV3 {
		switch {
		case strings.HasPrefix(endpoint, "items"):
			WriteJSON(w, http.StatusOK, map[string]any{
				"activeLoadouts": []map[string]any{
					{
						"deploymentId":       deploymentID,
						"accountId":          acc.AccountID,
						"loadoutType":        "CosmeticLoadout:LoadoutSchema_Character",
						"athenaItemId":       "sandbox_loadout",
						"creationTime":       profile.NowISO(),
						"updatedTime":        profile.NowISO(),
						"loadoutShuffleType": "DISABLED",
						"loadoutSlots":       []any{},
					},
				},
				"loadoutPresets": []any{},
			})
			return
		case strings.HasPrefix(endpoint, "active-loadout"), strings.HasPrefix(endpoint, "loadout-preset"):
			var incoming map[string]any
			_ = json.NewDecoder(r.Body).Decode(&incoming)
			if incoming == nil {
				incoming = map[string]any{}
			}
			incoming["deploymentId"] = deploymentID
			incoming["accountId"] = acc.AccountID
			if loadoutType != "" {
				incoming["loadoutType"] = loadoutType
			}
			incoming["updatedTime"] = profile.NowISO()
			WriteJSON(w, http.StatusOK, incoming)
			return
		}
	}

	switch {
	case strings.HasPrefix(endpoint, "active-loadout-group"):
		if r.Method == http.MethodPut || r.Method == http.MethodPost || r.Method == http.MethodPatch {
			var incoming map[string]any
			if err := json.NewDecoder(r.Body).Decode(&incoming); err == nil && incoming != nil {
				acc.LockerV4Group = incoming
				s.SaveLocked()
			}
		}
		WriteJSON(w, http.StatusOK, acc.LockerV4Group)
		return

	case strings.HasPrefix(endpoint, "loadout-presets"), strings.HasPrefix(endpoint, "loadout-group-preset"), strings.HasPrefix(endpoint, "loadout-preset"):
		if r.Method == http.MethodPut || r.Method == http.MethodPost {
			var incoming map[string]any
			if err := json.NewDecoder(r.Body).Decode(&incoming); err == nil && incoming != nil {
				acc.LockerV4Presets = incoming
				s.SaveLocked()
				WriteJSON(w, http.StatusOK, incoming)
				return
			}
		}
		WriteJSON(w, http.StatusOK, acc.LockerV4Presets)
		return

	case strings.HasPrefix(endpoint, "lock-in-immutable-item/"), strings.HasPrefix(endpoint, "companion-name"):
		WriteJSON(w, http.StatusOK, map[string]any{
			"deploymentId": deploymentID,
			"accountId":    acc.AccountID,
			"updatedTime":  profile.NowISO(),
		})
		return

	case strings.HasPrefix(endpoint, "cosmetic-data"):
		WriteJSON(w, http.StatusOK, map[string]any{
			"deploymentId": deploymentID,
			"accountId":    acc.AccountID,
			"cosmeticData": map[string]any{},
		})
		return

	case strings.HasPrefix(endpoint, "items"):
		WriteJSON(w, http.StatusOK, map[string]any{
			"deploymentId":       deploymentID,
			"accountId":          acc.AccountID,
			"activeLoadoutGroup": acc.LockerV4Group,
			"loadoutGroupPresets": []any{},
			"loadoutPresets":     []any{},
		})
		return

	default:
		WriteJSON(w, http.StatusOK, acc.LockerV4Group)
	}
}

func defaultLockerV4Group(accountID string, lo *profile.LockerLoadout) map[string]any {
	first := func(k string) string {
		if v := lo.Slots[k]; len(v) > 0 {
			return v[0]
		}
		return ""
	}
	return map[string]any{
		"deploymentId": "62a9473a2dca46b29ccf17577fcf42d7",
		"accountId":    accountID,
		"athenaItemId": "sandbox_loadout",
		"creationTime": profile.NowISO(),
		"updatedTime":  profile.NowISO(),
		"loadouts": map[string]any{
			"CosmeticLoadout:LoadoutSchema_Character": map[string]any{
				"loadoutSlots": []map[string]any{
					{"slotTemplate": "CosmeticLoadoutSlotTemplate:LoadoutSlot_Character", "equippedItemId": first("Character"), "itemCustomizations": []any{}},
					{"slotTemplate": "CosmeticLoadoutSlotTemplate:LoadoutSlot_Backpack", "equippedItemId": first("Backpack"), "itemCustomizations": []any{}},
					{"slotTemplate": "CosmeticLoadoutSlotTemplate:LoadoutSlot_Pickaxe", "equippedItemId": first("Pickaxe"), "itemCustomizations": []any{}},
					{"slotTemplate": "CosmeticLoadoutSlotTemplate:LoadoutSlot_Glider", "equippedItemId": first("Glider"), "itemCustomizations": []any{}},
					{"slotTemplate": "CosmeticLoadoutSlotTemplate:LoadoutSlot_Contrails", "equippedItemId": first("SkyDiveContrail"), "itemCustomizations": []any{}},
				},
				"shuffleType": "DISABLED",
			},
			"CosmeticLoadout:LoadoutSchema_Emotes": map[string]any{
				"loadoutSlots": []map[string]any{},
				"shuffleType":  "DISABLED",
			},
			"CosmeticLoadout:LoadoutSchema_Wraps": map[string]any{
				"loadoutSlots": []map[string]any{},
				"shuffleType":  "DISABLED",
			},
			"CosmeticLoadout:LoadoutSchema_Lobby": map[string]any{
				"loadoutSlots": []map[string]any{
					{"slotTemplate": "CosmeticLoadoutSlotTemplate:LoadoutSlot_LobbyMusic", "equippedItemId": first("MusicPack"), "itemCustomizations": []any{}},
					{"slotTemplate": "CosmeticLoadoutSlotTemplate:LoadoutSlot_LoadingScreen", "equippedItemId": first("LoadingScreen"), "itemCustomizations": []any{}},
				},
				"shuffleType": "DISABLED",
			},
		},
		"shuffleType": "DISABLED",
	}
}

func HandleBRInventory(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	s.Mu.RLock()
	acc := s.Accounts[s.DefaultAccID]
	gold := 5000
	if acc != nil {
		gold = acc.GoldBars
	}
	s.Mu.RUnlock()
	WriteJSON(w, http.StatusOK, map[string]any{
		"stash": map[string]any{
			"globalcash": gold,
		},
	})
}

func HandlePrivacySettings(w http.ResponseWriter, r *http.Request) {
	parts := strings.Split(strings.Trim(r.URL.Path, "/"), "/")
	aid := "nihon"
	if len(parts) > 0 {
		aid = parts[len(parts)-1]
	}
	WriteJSON(w, http.StatusOK, map[string]any{
		"accountId": aid,
		"optOutOfPublicLeaderboards": false,
	})
}
