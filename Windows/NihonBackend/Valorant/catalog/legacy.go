package catalog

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
