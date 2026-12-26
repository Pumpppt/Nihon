package state

import (
	"encoding/json"
	"sort"
)

// Account stores all state for a single Project Playtime player.
// SteamID and Username are populated dynamically from the game's Steam auth ticket.
type Account struct {
	SteamID                string         `json:"steamId"`
	Username               string         `json:"username"`
	Coins                  int            `json:"coins"`
	Tickets                int            `json:"tickets"`
	XP                     int            `json:"xp"`
	Level                  int            `json:"level"`
	ActivePremiumToyBox    bool           `json:"activePremiumToyBox"`
	Inventory              map[int]bool   `json:"inventory"`
	Perks                  map[string]int `json:"perks"`
	Rewards                []int          `json:"rewards"`
	DailyStreak            int            `json:"dailyStreak"`
	DailyClaimed           bool           `json:"dailyClaimed"`
	HostQuitPenaltySeconds int            `json:"hostQuitPenaltySeconds"`
}

func newAccount(steamID, username string) *Account {
	perks := make(map[string]int, len(DefaultPerkIDs))
	for _, id := range DefaultPerkIDs {
		perks[id] = 3
	}
	return &Account{
		SteamID:             steamID,
		Username:            username,
		Coins:               99999,
		Tickets:             99999,
		XP:                  5000,
		Level:               10,
		ActivePremiumToyBox: true,
		Inventory:           map[int]bool{},
		Perks:               perks,
		Rewards:             []int{},
		DailyStreak:         1,
	}
}

func (a *Account) LevelPayload() map[string]any {
	beginXP := XPForLevel(a.Level)
	nextXP := XPForLevel(a.Level + 1)
	xp := a.XP
	if xp < beginXP {
		xp = beginXP
	}
	return map[string]any{
		"xp":                       xp,
		"level":                    a.Level,
		"activePremiumToyBox":      a.ActivePremiumToyBox,
		"beginningOfLevelInXP":     beginXP,
		"beginningOfNextLevelInXP": nextXP,
	}
}

func (a *Account) PerksPayload() map[string]any {
	list := make([]PerkItem, 0, len(a.Perks))
	for id, lvl := range a.Perks {
		list = append(list, PerkItem{ID: id, Level: lvl})
	}
	return map[string]any{"perks": list}
}

func (a *Account) RewardsPayload() map[string]any {
	items := make([]RewardItem, 0, len(a.Rewards))
	for _, id := range a.Rewards {
		items = append(items, RewardItem{ID: id})
	}
	return map[string]any{"items": items}
}

func (a *Account) BuildInventoryJSON(unlockAll bool, baseCache []byte) []byte {
	if unlockAll && len(a.Inventory) == 0 {
		return baseCache
	}
	var items []InventoryItem
	if unlockAll {
		items = make([]InventoryItem, 0, MaxUnlockCosmeticID+len(a.Inventory))
		for id := 1; id <= MaxUnlockCosmeticID; id++ {
			items = append(items, InventoryItem{ID: id, Name: ""})
		}
		extra := make([]int, 0, len(a.Inventory))
		for id, owned := range a.Inventory {
			if owned && id > MaxUnlockCosmeticID {
				extra = append(extra, id)
			}
		}
		sort.Ints(extra)
		for _, id := range extra {
			items = append(items, InventoryItem{ID: id, Name: ""})
		}
	} else {
		ids := make([]int, 0, len(a.Inventory))
		for id, owned := range a.Inventory {
			if owned {
				ids = append(ids, id)
			}
		}
		sort.Ints(ids)
		items = make([]InventoryItem, 0, len(ids))
		for _, id := range ids {
			items = append(items, InventoryItem{ID: id, Name: ""})
		}
	}
	raw, err := json.Marshal(map[string]any{"items": items})
	if err != nil {
		return []byte(`{"items":[]}`)
	}
	return raw
}
