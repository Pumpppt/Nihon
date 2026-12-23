package catalog

import (
	_ "embed"
	"encoding/json"
	"sync"
)

//go:embed val_108_catalog.json
var val108CatalogRaw []byte

var (
	val108Once        sync.Once
	val108Catalog     map[string][]string
	val108ContractSet map[string]bool
)

func load108Catalog() {
	val108Once.Do(func() {
		val108Catalog = map[string][]string{}
		_ = json.Unmarshal(val108CatalogRaw, &val108Catalog)
		val108ContractSet = map[string]bool{
			ActiveStoryContractID: true,
		}
		for _, id := range val108Catalog[ItemTypeContracts] {
			val108ContractSet[id] = true
		}
	})
}

// Get108Items returns the exact release-01.08 ItemIDs for a given ItemTypeID.
func Get108Items(itemTypeID string) []string {
	load108Catalog()
	if itemTypeID == ItemTypeContractsLegacy {
		return val108Catalog[ItemTypeContracts]
	}
	return val108Catalog[itemTypeID]
}

// Has108Contract returns true if the ContractDefinitionID exists in release-01.08.
func Has108Contract(contractID string) bool {
	load108Catalog()
	return val108ContractSet[contractID]
}

// FilterContractDefs108 strips Kingdom Credits (CurrencyKC) rewards that do not exist in 1.08.
func FilterContractDefs108(raw []byte) []byte {
	var doc any
	if err := json.Unmarshal(raw, &doc); err != nil {
		return raw
	}
	cleaned := stripKCRewards(doc)
	out, err := json.Marshal(cleaned)
	if err != nil {
		return raw
	}
	return out
}

func stripKCRewards(v any) any {
	switch val := v.(type) {
	case map[string]any:
		for k, child := range val {
			val[k] = stripKCRewards(child)
		}
		return val
	case []any:
		out := make([]any, 0, len(val))
		for _, elem := range val {
			if m, ok := elem.(map[string]any); ok {
				if cid, _ := m["CurrencyID"].(string); cid == CurrencyKC {
					continue
				}
				if iid, _ := m["ItemID"].(string); iid == CurrencyKC {
					continue
				}
				if rew, ok := m["Reward"].(map[string]any); ok {
					if cid, _ := rew["CurrencyID"].(string); cid == CurrencyKC {
						continue
					}
					if iid, _ := rew["ItemID"].(string); iid == CurrencyKC {
						continue
					}
				}
			}
			out = append(out, stripKCRewards(elem))
		}
		return out
	default:
		return v
	}
}
