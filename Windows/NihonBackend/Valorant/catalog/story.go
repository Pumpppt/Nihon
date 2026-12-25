package catalog

import (
	"encoding/json"
	"sync"
)

var contractDefs = sync.OnceValue(buildContractDefs)

// Definitions is every contract definition. Legacy clients get no Kingdom Credits.
func Definitions(legacy bool) any {
	defs := contractDefs()
	var out any = map[string]any{"Version": 1, "Definitions": defs, "ContractDefinitions": defs, "NPEContractID": zeroGUID}
	if legacy {
		raw, _ := json.Marshal(out)
		var doc any
		_ = json.Unmarshal(raw, &doc)
		return stripKCRewards(doc)
	}
	return out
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
