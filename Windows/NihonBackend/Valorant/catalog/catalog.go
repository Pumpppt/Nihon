package catalog

import (
	"encoding/json"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"time"
)

const (
	ItemTypeAgents          = "01bb38e1-da47-4e6a-9b3d-945fe4655707"
	ItemTypeContracts       = "f85cb6f7-33e5-4dc8-b609-ec7212301948"
	ItemTypeContractsLegacy = "0381b6a6-e901-4225-a30c-b18afc6d0ad4"
	ItemTypeSprays          = "d5f120f8-ff8c-4aac-92ea-f2b5acbe9475"
	ItemTypeSprayLevels     = "290f8769-97c6-492a-a1a8-caacf3d5b325"
	ItemTypeGunBuddies      = "dd3bf334-87f3-40bd-b043-682a57a8dc3a"
	ItemTypeGunBuddyBase    = "77258665-71d1-4623-bc72-44db9bd5b3b3"
	ItemTypeWeapons         = "51c9eb99-3e6b-4658-801f-a5a7fd64bb9d"
	ItemTypePlayerCards     = "3f296c07-64c3-494c-923b-fe692a4fa1bd"
	ItemTypeSkinLevels      = "e7c63390-eda7-46e0-bb7a-a6abdacd2433"
	ItemTypeSkinChromas     = "3ad1b2b2-acdb-4524-852f-954a76ddae0a"
	ItemTypePlayerTitles    = "de7caa6b-adf7-4588-bbd1-143831e786c6"
	ItemTypeSkins           = "bcef87d6-209b-46c6-8b19-fbe40bd95abc"
	ItemTypeLevelBorders    = "6520634c-bd1e-4fc4-81af-cac5dc723105"
	ItemTypeFlex            = "ac3c307a-368f-4db8-940d-68914b26d89a"

	// PermanentEntitlementTypeID is required in each entitlement's "TypeID" field
	// so the Valorant client recognizes the item as permanently owned.
	EntitlementTypePermanent = "4e60e748-bce6-4faa-9327-ebbe6089d5fe"

	CurrencyVP        = "85ad13f7-3d1b-5128-9eb2-7cd8ee0b5741"
	CurrencyRadianite = "e59aa87c-4cbf-517a-5983-6e81511be9b7"
	CurrencyKC        = "85ca954a-41f2-ce94-9b45-8ca3dd39a00d"

	ActiveEpisodeID       = "0df5adb9-4dcb-6899-1306-3e9860661dd3"
	ActiveSeasonID        = "0530b9c4-4980-f2ee-df5d-09864cd00542"
	ActiveStoryContractID = "e5c5ee7c-ac93-4f3b-8b76-cc7a2c66bf24"
	FeaturedBundleAssetID = "1ba50cf0-46dd-848f-13a9-dc92fb0a3e3b"
)

type StoreOfferDef struct {
	OfferID    string
	ItemTypeID string
	ItemID     string
	CostVP     int
}

var (
	dynamicCatalogOnce sync.Once
	dynamicCatalogMu   sync.RWMutex
	dynamicByType      = map[string][]string{}
	dynamicContracts   []string
)

// ensureDynamicCatalogLoaded scans valorant_json near the executable or cwd
// and merges any captured entitlements/contracts not already in the static catalog.
func ensureDynamicCatalogLoaded() {
	dynamicCatalogOnce.Do(func() {
		candidates := []string{"valorant_json"}
		if exe, err := os.Executable(); err == nil {
			candidates = append(candidates, filepath.Join(filepath.Dir(exe), "valorant_json"))
		}

		merged := map[string][]string{}
		seenByType := map[string]map[string]bool{}
		seenContracts := map[string]bool{ActiveStoryContractID: true}
		for _, c := range allAgentContractIDs {
			seenContracts[c] = true
		}

		addID := func(itemType, id string) {
			if id == "" {
				return
			}
			if seenByType[itemType] == nil {
				seenByType[itemType] = map[string]bool{}
				for _, baseID := range staticIDsForItemType(itemType) {
					seenByType[itemType][baseID] = true
				}
			}
			if !seenByType[itemType][id] {
				seenByType[itemType][id] = true
				merged[itemType] = append(merged[itemType], id)
			}
		}

		var extraContracts []string
		for _, dir := range candidates {
			entries, err := os.ReadDir(dir)
			if err != nil {
				continue
			}
			for _, ent := range entries {
				if ent.IsDir() || !strings.HasSuffix(ent.Name(), ".json") {
					continue
				}
				name := ent.Name()
				if !strings.Contains(name, "_store_v1_entitlements_") && !strings.Contains(name, "_contracts_v1_contracts_") {
					continue
				}
				raw, err := os.ReadFile(filepath.Join(dir, name))
				if err != nil {
					continue
				}
				var doc map[string]any
				if json.Unmarshal(raw, &doc) != nil {
					continue
				}
				if ents, ok := doc["Entitlements"].([]any); ok {
					tid, _ := doc["ItemTypeID"].(string)
					if tid == "" {
						continue
					}
					for _, e := range ents {
						if em, ok := e.(map[string]any); ok {
							if id, ok := em["ItemID"].(string); ok {
								addID(tid, id)
							}
						}
					}
				}
				if cs, ok := doc["Contracts"].([]any); ok {
					for _, c := range cs {
						if cm, ok := c.(map[string]any); ok {
							if cid, ok := cm["ContractDefinitionID"].(string); ok && cid != "" && !seenContracts[cid] {
								seenContracts[cid] = true
								extraContracts = append(extraContracts, cid)
							}
						}
					}
				}
			}
		}

		dynamicCatalogMu.Lock()
		dynamicByType = merged
		dynamicContracts = extraContracts
		dynamicCatalogMu.Unlock()
	})
}

func staticIDsForItemType(itemTypeID string) []string {
	switch itemTypeID {
	case ItemTypeAgents:
		return allAgentIDs
	case ItemTypeWeapons:
		return allWeaponIDs
	case ItemTypeContracts, ItemTypeContractsLegacy:
		out := make([]string, 0, 1+len(allAgentContractIDs))
		out = append(out, ActiveStoryContractID)
		out = append(out, allAgentContractIDs...)
		return out
	case ItemTypeSprays:
		return allSprayIDs
	case ItemTypeSprayLevels:
		return allSprayLevelIDs
	case ItemTypeGunBuddies:
		return allBuddyIDs
	case ItemTypeGunBuddyBase:
		return allBuddyBaseIDs
	case ItemTypePlayerCards:
		return allPlayerCardIDs
	case ItemTypeSkins:
		return allSkinIDs
	case ItemTypeSkinLevels:
		return allSkinLevelIDs
	case ItemTypeSkinChromas:
		return allSkinChromaIDs
	case ItemTypePlayerTitles:
		return allPlayerTitleIDs
	default:
		return nil
	}
}

func requiresInstanceID(itemTypeID string) bool {
	return itemTypeID == ItemTypeGunBuddies
}

func CatalogIDsForItemType(itemTypeID string) []string {
	ensureDynamicCatalogLoaded()
	base := staticIDsForItemType(itemTypeID)
	dynamicCatalogMu.RLock()
	extra := dynamicByType[itemTypeID]
	dynamicCatalogMu.RUnlock()
	if len(extra) == 0 {
		return base
	}
	out := make([]string, 0, len(base)+len(extra))
	out = append(out, base...)
	out = append(out, extra...)
	return out
}

func BuildEntitlementsForType(itemTypeID string, extraOwned []string) []map[string]any {
	return BuildEntitlementsForVersion(itemTypeID, extraOwned, "")
}

func BuildEntitlementsForVersion(itemTypeID string, extraOwned []string, clientVersion string) []map[string]any {
	seen := map[string]bool{}
	var ids []string

	if itemTypeID == ItemTypeAgents && strings.HasPrefix(clientVersion, "release-01.08") {
		ids = Get108Items(itemTypeID)
	} else {
		// Merge extracted 1.08 IDs + full catalog IDs so color-named skin variants (chromas),
		// skin levels, and contract entitlements are never missed.
		items108 := Get108Items(itemTypeID)
		full := CatalogIDsForItemType(itemTypeID)
		ids = make([]string, 0, len(items108)+len(full))
		ids = append(ids, items108...)
		ids = append(ids, full...)
	}

	withInstance := requiresInstanceID(itemTypeID)
	out := make([]map[string]any, 0, len(ids)+len(extraOwned))
	appendEntry := func(id string) {
		if id == "" || seen[id] {
			return
		}
		seen[id] = true
		entry := map[string]any{
			"TypeID": EntitlementTypePermanent,
			"ItemID": id,
		}
		if withInstance {
			entry["InstanceID"] = id
		}
		out = append(out, entry)
	}
	for _, id := range ids {
		appendEntry(id)
	}
	for _, id := range extraOwned {
		appendEntry(id)
	}
	return out
}

func AllStoreOffers() []StoreOfferDef {
	out := make([]StoreOfferDef, 0, len(featuredBundleOffers)+len(dailyShopOffers))
	out = append(out, featuredBundleOffers...)
	out = append(out, dailyShopOffers...)
	return out
}

func BuildStoreOffers() map[string]any {
	now := time.Now().UTC().Add(-24 * time.Hour).Format(time.RFC3339)
	all := AllStoreOffers()
	offers := make([]map[string]any, 0, len(all))
	for _, o := range all {
		offers = append(offers, map[string]any{
			"OfferID":          o.OfferID,
			"IsDirectPurchase": true,
			"StartDate":        now,
			"Cost": map[string]int{
				CurrencyVP: o.CostVP,
			},
			"Rewards": []map[string]any{
				{
					"ItemTypeID": o.ItemTypeID,
					"ItemID":     o.ItemID,
					"Quantity":   1,
				},
			},
		})
	}
	return map[string]any{
		"Offers":                offers,
		"UpgradeCurrencyOffers": []any{},
	}
}

func BuildStorefront() map[string]any {
	bundleItems := make([]map[string]any, 0, len(featuredBundleOffers))
	for _, o := range featuredBundleOffers {
		disc := int(float64(o.CostVP) * 0.67)
		bundleItems = append(bundleItems, map[string]any{
			"Item": map[string]any{
				"ItemTypeID": o.ItemTypeID,
				"ItemID":     o.ItemID,
				"Amount":     1,
			},
			"BasePrice":       o.CostVP,
			"CurrencyID":      CurrencyVP,
			"DiscountPercent": 0.33,
			"DiscountedPrice": disc,
			"IsPromoItem":     false,
		})
	}
	bundle := map[string]any{
		"ID":                         FeaturedBundleAssetID,
		"DataAssetID":                FeaturedBundleAssetID,
		"CurrencyID":                 CurrencyVP,
		"Items":                      bundleItems,
		"DurationRemainingInSeconds": 604800,
		"WholesaleOnly":              false,
	}
	singleOffers := make([]string, 0, len(dailyShopOffers))
	for _, o := range dailyShopOffers {
		singleOffers = append(singleOffers, o.OfferID)
	}
	return map[string]any{
		"FeaturedBundle": map[string]any{
			"Bundle":                           bundle,
			"Bundles":                          []map[string]any{bundle},
			"BundleRemainingDurationInSeconds": 604800,
		},
		"SkinsPanelLayout": map[string]any{
			"SingleItemOffers":                           singleOffers,
			"SingleItemOffersRemainingDurationInSeconds": 86400,
		},
	}
}

func BuildPlayerContracts(puuid, activeSpecial string) map[string]any {
	return BuildPlayerContractsForVersion(puuid, activeSpecial, "")
}

func BuildPlayerContractsForVersion(puuid, activeSpecial, clientVersion string) map[string]any {
	ensureDynamicCatalogLoaded()
	if activeSpecial == "" {
		activeSpecial = "00000000-0000-0000-0000-000000000000"
	}

	is108 := strings.HasPrefix(clientVersion, "release-01.08")

	dynamicCatalogMu.RLock()
	extra := append([]string(nil), dynamicContracts...)
	dynamicCatalogMu.RUnlock()

	contracts := make([]map[string]any, 0, 1+len(allAgentContractIDs)+len(extra))
	contracts = append(contracts, map[string]any{
		"ContractDefinitionID": ActiveStoryContractID,
		"ContractProgression": map[string]any{
			"TotalProgressionEarned":        1000000,
			"TotalProgressionEarnedVersion": 1,
			"HighestRewardedLevel": map[string]int{
				ActiveStoryContractID:   50,
				storyPremScheduleSuffix: 50,
			},
		},
		"ProgressionLevelReached":     50,
		"ProgressionTowardsNextLevel": 0,
	})

	seen := map[string]bool{ActiveStoryContractID: true}
	appendContract := func(cid string) {
		if cid == "" || seen[cid] {
			return
		}
		if is108 && !Has108Contract(cid) {
			return
		}
		seen[cid] = true
		contracts = append(contracts, map[string]any{
			"ContractDefinitionID": cid,
			"ContractProgression": map[string]any{
				"TotalProgressionEarned":        200000,
				"TotalProgressionEarnedVersion": 1,
				"HighestRewardedLevel": map[string]int{
					cid: 10,
				},
			},
			"ProgressionLevelReached":     10,
			"ProgressionTowardsNextLevel": 0,
		})
	}
	for _, cid := range allAgentContractIDs {
		appendContract(cid)
	}
	if is108 {
		for _, cid := range Get108Items(ItemTypeContracts) {
			appendContract(cid)
		}
	} else {
		for _, cid := range extra {
			appendContract(cid)
		}
	}

	now := time.Now().UTC()
	return map[string]any{
		"Version":               1,
		"Subject":               puuid,
		"Contracts":             contracts,
		"ProcessedMatches":      []any{},
		"ActiveSpecialContract": activeSpecial,
		"Missions":              []any{},
		"MissionMetadata": map[string]any{
			"NPECompleted":     true,
			"WeeklyCheckpoint": now.Format(time.RFC3339),
			"WeeklyRefillTime": now.Add(7 * 24 * time.Hour).Format(time.RFC3339),
		},
	}
}

func BuildPatchNotes(locale string) map[string]any {
	if locale == "" {
		locale = "fr_FR"
	}
	now := time.Now().UTC().Format(time.RFC3339)
	return map[string]any{
		"version": "1.08",
		"locale":  locale,
		"title":   "Nihon VALORANT — Patch Notes 1.08",
		"date":    now,
		"url":     "http://127.0.0.1:5595/",
		"notes": []map[string]any{
			{
				"id":          "nihon-patch-0108",
				"title":       "Nihon Private Server — Patch 1.08",
				"description": "All Agents unlocked, all cosmetics unlocked, Battle Pass active, Shop & Settings persistence enabled.",
				"date":        now,
				"category":    "Patch Notes",
				"url":         "http://127.0.0.1:5595/",
			},
		},
	}
}

func BuildNews() map[string]any {
	now := time.Now().UTC().Format(time.RFC3339)
	return map[string]any{
		"news": []map[string]any{
			{
				"id":       "nihon-welcome",
				"title":    "Welcome to Nihon VALORANT",
				"subtitle": "Episode 1 Act 2 (01.08) Private Server",
				"body":     "All agents, cosmetics, battle pass tiers, daily shop, and saved settings are active.",
				"date":     now,
				"url":      "http://127.0.0.1:5595/",
			},
			{
				"id":       "nihon-patch-notes",
				"title":    "VALORANT Patch Notes 1.08",
				"subtitle": "Latest server updates",
				"body":     "Custom Riot ID support from the launcher, persistent roaming settings, and full collection unlock.",
				"date":     now,
				"url":      "http://127.0.0.1:5595/",
			},
		},
	}
}
