package catalog

import (
	"encoding/json"
	"strings"
	"sync"
)

const (
	zeroGUID                = "00000000-0000-0000-0000-000000000000"
	storyFreeScheduleSuffix = "00000000-0000-0000-0000-000000000001"
	storyPremScheduleSuffix = "00000000-0000-0000-0000-000000000002"
)

var (
	contractDefsOnce sync.Once
	contractDefsList []map[string]any
)

func rewardItemType(t string) string {
	switch t {
	case "Spray":
		return ItemTypeSprays
	case "SprayLevel":
		return ItemTypeSprayLevels
	case "PlayerCard":
		return ItemTypePlayerCards
	case "Title":
		return ItemTypePlayerTitles
	case "EquippableSkin":
		return ItemTypeSkins
	case "EquippableSkinLevel":
		return ItemTypeSkinLevels
	case "EquippableSkinChroma":
		return ItemTypeSkinChromas
	case "EquippableCharm":
		return ItemTypeGunBuddyBase
	case "EquippableCharmLevel":
		return ItemTypeGunBuddies
	case "Agent":
		return ItemTypeAgents
	}
	return ""
}

type rawReward struct {
	Amount int64
	Type   string
	UUID   string
}

func emptyGrant() map[string]any {
	return map[string]any{
		"EntitlementRewards": []map[string]any{},
		"WalletRewards":      []map[string]any{},
	}
}

func (r rawReward) grant() map[string]any {
	ent := []map[string]any{}
	wal := []map[string]any{}
	if r.Type == "Currency" {
		if r.UUID != "" && r.UUID != CurrencyKC {
			wal = append(wal, map[string]any{"CurrencyID": r.UUID, "Amount": r.Amount})
		}
	} else if it := rewardItemType(r.Type); it != "" && r.UUID != "" {
		ent = append(ent, map[string]any{"ItemTypeID": it, "ItemID": r.UUID, "Amount": r.Amount})
	}
	return map[string]any{"EntitlementRewards": ent, "WalletRewards": wal}
}

func mergeGrants(rewards []rawReward) map[string]any {
	ent := []map[string]any{}
	wal := []map[string]any{}
	for _, r := range rewards {
		if r.Type == "Currency" {
			if r.UUID != "" && r.UUID != CurrencyKC {
				wal = append(wal, map[string]any{"CurrencyID": r.UUID, "Amount": r.Amount})
			}
		} else if it := rewardItemType(r.Type); it != "" && r.UUID != "" {
			ent = append(ent, map[string]any{"ItemTypeID": it, "ItemID": r.UUID, "Amount": r.Amount})
		}
	}
	return map[string]any{"EntitlementRewards": ent, "WalletRewards": wal}
}

func buildContractDefs() []map[string]any {
	var parsed struct {
		Definitions []struct {
			ID      string
			Name    string
			Content struct {
				PremiumVPCost int
				RelationID    string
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
	}
	clean := strings.ReplaceAll(rawContractDefinitionsJSON, `"FreeRewards":null`, `"FreeRewards":[]`)
	if json.Unmarshal([]byte(clean), &parsed) != nil {
		return []map[string]any{}
	}
	out := make([]map[string]any, 0, len(parsed.Definitions))
	for _, d := range parsed.Definitions {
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
					"ID": storyPremScheduleSuffix,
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

func contractDefs() []map[string]any {
	contractDefsOnce.Do(func() { contractDefsList = buildContractDefs() })
	return contractDefsList
}

func AllContractDefinitionsPayload() []byte {
	defs := contractDefs()
	b, _ := json.Marshal(map[string]any{
		"Version":             1,
		"Definitions":         defs,
		"ContractDefinitions": defs,
		"NPEContractID":       zeroGUID,
	})
	return b
}

// StoryPayload returns the active story contract with its fields at top level,
// plus wrapped copies so either parsing style finds it.
func StoryPayload() map[string]any {
	var story map[string]any
	for _, d := range contractDefs() {
		if id, _ := d["ID"].(string); id == ActiveStoryContractID {
			story = d
			break
		}
	}
	out := map[string]any{"Version": 1}
	if story == nil {
		out["Definitions"] = []any{}
		return out
	}
	for k, v := range story {
		out[k] = v
	}
	out["Definitions"] = []any{story}
	out["ContractDefinitions"] = []any{story}
	out["Contract"] = story
	return out
}
