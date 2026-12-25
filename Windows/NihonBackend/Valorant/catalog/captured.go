package catalog

import (
	"encoding/json"
	"os"
	"path/filepath"
	"sync"
)

type captures struct {
	items     map[string][]string
	contracts []string
}

// captured merges real responses saved in a "captures" folder, next to the
// executable or in the working directory. Files are recognised by content.
var captured = sync.OnceValue(func() captures {
	out := captures{items: map[string][]string{}}
	dirs := []string{"captures"}
	if exe, err := os.Executable(); err == nil {
		dirs = append(dirs, filepath.Join(filepath.Dir(exe), "captures"))
	}
	for _, dir := range dirs {
		files, _ := filepath.Glob(filepath.Join(dir, "*.json"))
		for _, file := range files {
			var doc struct {
				ItemTypeID   string
				Entitlements []struct{ ItemID string }
				Contracts    []struct{ ContractDefinitionID string }
			}
			raw, err := os.ReadFile(file)
			if err != nil || json.Unmarshal(raw, &doc) != nil {
				continue
			}
			for _, e := range doc.Entitlements {
				if doc.ItemTypeID != "" && e.ItemID != "" {
					out.items[doc.ItemTypeID] = append(out.items[doc.ItemTypeID], e.ItemID)
				}
			}
			for _, c := range doc.Contracts {
				out.contracts = append(out.contracts, c.ContractDefinitionID)
			}
		}
	}
	return out
})
