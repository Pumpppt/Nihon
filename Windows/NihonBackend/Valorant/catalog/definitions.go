package catalog

import (
	"encoding/json"

	"nihon/backend/Valorant/responses"
)

type definition struct {
	ID      string
	Name    string
	Content struct {
		PremiumVPCost int
		RelationType  string
		Chapters      []struct {
			FreeRewards []rawReward
			Levels      []struct {
				Reward rawReward
				XP     uint32
			}
		}
	}
}

func buildContractDefs() []map[string]any {
	var order []string
	_ = json.Unmarshal(responses.Load("catalog/contract-order.json"), &order)
	out := make([]map[string]any, 0, len(order))
	for _, id := range order {
		var d definition
		if json.Unmarshal(responses.Load("catalog/contracts/"+id+".json"), &d) != nil {
			continue
		}
		deltas := []uint32{}
		premiumLevels := []map[string]any{}
		freeLevels := []map[string]any{}
		hasFreeRewards := false

		for _, ch := range d.Content.Chapters {
			n := len(ch.Levels)
			for i, lv := range ch.Levels {
				deltas = append(deltas, lv.XP)
				premiumLevels = append(premiumLevels, lv.Reward.grant())
				if i == n-1 && len(ch.FreeRewards) > 0 {
					hasFreeRewards = true
					freeLevels = append(freeLevels, mergeGrants(ch.FreeRewards))
				} else {
					freeLevels = append(freeLevels, emptyGrant())
				}
			}
		}

		ctype := "Special"
		if d.Content.RelationType == "Season" {
			ctype = "Story"
		}
		cost := d.Content.PremiumVPCost
		if cost < 0 {
			cost = 0
		}

		var rewardSchedules []map[string]any
		if ctype == "Story" && hasFreeRewards {
			rewardSchedules = []map[string]any{
				{
					"ID":              d.ID,
					"Prerequisites":   map[string]any{"RequiredEntitlements": []any{}},
					"RewardsPerLevel": freeLevels,
				},
				{
					"ID": storyPremSchedule,
					"Prerequisites": map[string]any{
						"RequiredEntitlements": []map[string]any{
							{"ItemTypeID": ItemTypeContracts, "ItemID": d.ID},
						},
					},
					"RewardsPerLevel": premiumLevels,
				},
			}
		} else {
			rewardSchedules = []map[string]any{{
				"ID":              d.ID,
				"Prerequisites":   map[string]any{"RequiredEntitlements": []any{}},
				"RewardsPerLevel": premiumLevels,
			}}
		}

		out = append(out, map[string]any{
			"ID":                      d.ID,
			"Name":                    d.Name,
			"LocalizedNamesByCulture": map[string]string{},
			"AssetName":               "",
			"AssetPath":               "",
			"DevelopmentOnly":         false,
			"BaseContent":             false,
			"ContractType":            ctype,
			"ProgressionSchedule": map[string]any{
				"ProgressionCurrencyID":    zeroGUID,
				"ProgressionDeltaPerLevel": deltas,
			},
			"AlternateProgressionSchedules": []any{},
			"RewardSchedules":               rewardSchedules,
			"PremiumContractDetails": map[string]any{
				"Entitlement":        map[string]any{"ItemTypeID": ItemTypeContracts, "ItemID": d.ID},
				"PurchaseCurrencyID": CurrencyVP,
				"PurchaseCost":       cost,
			},
		})
	}
	return out
}
