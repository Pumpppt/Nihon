package catalog

import (
	"encoding/json"
	"sync"

	"nihon/backend/Valorant/responses"
)

func readIDs(dir string) (out []string) {
	for _, file := range responses.List(dir) {
		var part []string
		if json.Unmarshal(responses.Load(file), &part) == nil {
			out = append(out, part...)
		}
	}
	return out
}

var (
	cacheMu sync.Mutex
	cache   = map[string][]string{}
)

func cached(dir string) []string {
	cacheMu.Lock()
	defer cacheMu.Unlock()
	ids, ok := cache[dir]
	if !ok {
		ids = readIDs(dir)
		cache[dir] = ids
	}
	return ids
}

func legacyIDs(itemType string) []string {
	if itemType == ItemTypeContractsLegacy {
		itemType = ItemTypeContracts
	}
	return cached("catalog/legacy/" + itemType)
}

func currentIDs(itemType string) []string {
	var out []string
	if itemType == ItemTypeContracts || itemType == ItemTypeContractsLegacy {
		out = append(out, ActiveStoryContractID)
	}
	if folder := folders[itemType]; folder != "" {
		out = append(out, cached("catalog/items/"+folder)...)
	}
	return concat(out, captured().items[itemType])
}
