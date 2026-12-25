package catalog

// Entitlements lists the items of one type: the whole catalog plus whatever
// the player bought.
func Entitlements(itemType string, owned []string, legacy bool) []map[string]any {
	var ids []string
	if legacy && itemType == ItemTypeAgents {
		ids = legacyIDs(itemType)
	} else {
		ids = concat(legacyIDs(itemType), currentIDs(itemType))
	}
	seen := map[string]bool{}
	out := []map[string]any{}
	for _, id := range concat(ids, owned) {
		if id == "" || seen[id] {
			continue
		}
		seen[id] = true
		entry := map[string]any{"TypeID": EntitlementTypePermanent, "ItemID": id}
		if itemType == ItemTypeGunBuddies {
			entry["InstanceID"] = id
		}
		out = append(out, entry)
	}
	return out
}
