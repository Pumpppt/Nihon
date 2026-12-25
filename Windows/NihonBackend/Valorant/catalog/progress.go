package catalog

import (
	"slices"
	"time"
)

func progression(id string, earned, level int, rewarded map[string]int) map[string]any {
	return map[string]any{
		"ContractDefinitionID": id,
		"ContractProgression": map[string]any{
			"TotalProgressionEarned": earned, "TotalProgressionEarnedVersion": 1, "HighestRewardedLevel": rewarded,
		},
		"ProgressionLevelReached": level, "ProgressionTowardsNextLevel": 0,
	}
}

// PlayerContracts is the contract progress of one player.
func PlayerContracts(puuid, activeSpecial string, legacy bool) map[string]any {
	story := progression(ActiveStoryContractID, 1000000, 50, map[string]int{ActiveStoryContractID: 50, storyPremSchedule: 50})
	list := []map[string]any{story}
	seen := map[string]bool{ActiveStoryContractID: true}
	extra := captured().contracts
	if legacy {
		extra = legacyIDs(ItemTypeContracts)
	}
	known := legacyIDs(ItemTypeContracts)
	for _, id := range concat(cached("catalog/items/agent-contracts"), extra) {
		if id == "" || seen[id] || (legacy && !slices.Contains(known, id)) {
			continue
		}
		seen[id] = true
		list = append(list, progression(id, 200000, 10, map[string]int{id: 10}))
	}
	now := time.Now().UTC()
	return map[string]any{
		"Version": 1, "Subject": puuid, "Contracts": list, "ProcessedMatches": []any{},
		"ActiveSpecialContract": activeSpecial, "Missions": []any{},
		"MissionMetadata": map[string]any{
			"NPECompleted": true, "WeeklyCheckpoint": now.Format(time.RFC3339),
			"WeeklyRefillTime": now.AddDate(0, 0, 7).Format(time.RFC3339),
		},
	}
}
