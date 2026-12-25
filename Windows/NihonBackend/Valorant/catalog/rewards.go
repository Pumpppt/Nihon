package catalog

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

func (r rawReward) grant() map[string]any { return mergeGrants([]rawReward{r}) }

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
