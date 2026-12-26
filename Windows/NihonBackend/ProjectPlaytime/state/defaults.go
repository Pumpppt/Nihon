package state

import "encoding/json"

const MaxUnlockCosmeticID = 850

var DefaultPerkIDs = []string{
	// Survivor perks (EPerkType)
	"ClawCollector", "PT_ClawCollector",
	"DistantSavior", "PT_DistantSavior",
	"Genius", "PT_Genius",
	"Leadership", "PT_Leadership",
	"LeaveNoTrace", "PT_LeaveNoTrace",
	"MasterPianist", "PT_MasterPianist",
	"Pathfinder", "PT_Pathfinder",
	"PowerWalker", "PT_PowerWalker",
	"PunchingBag", "PT_PunchingBag",
	"PuzzlePicasso", "PT_PuzzlePicasso",
	"ShadowWalker", "PT_ShadowWalker",
	"ThinkFast", "PT_ThinkFast",
	// Monster sabotages (ESabotageType)
	"AutoCarry", "ST_AutoCarry",
	"BoobyTrap", "ST_BoobyTrap",
	"Directionless", "ST_Directionless",
	"LivingNightmare", "ST_LivingNightmare",
	"NoEscape", "ST_NoEscape",
	"NoPack", "ST_NoPack",
	"Shutdown", "ST_Shutdown",
	"TotalLockdown", "ST_TotalLockdown",
}

type InventoryItem struct {
	ID   int    `json:"id"`
	Name string `json:"name"`
}

type RewardItem struct {
	ID int `json:"id"`
}

type PerkItem struct {
	ID    string `json:"id"`
	Level int    `json:"level"`
}

func XPForLevel(level int) int {
	if level <= 1 {
		return 0
	}
	return (level - 1) * 500
}

func defaultInventoryCache() []byte {
	items := make([]InventoryItem, 0, MaxUnlockCosmeticID)
	for id := 1; id <= MaxUnlockCosmeticID; id++ {
		items = append(items, InventoryItem{ID: id, Name: ""})
	}
	raw, err := json.Marshal(map[string]any{"items": items})
	if err != nil {
		return []byte(`{"items":[]}`)
	}
	return raw
}
