package profile

import (
	"encoding/json"
	"strings"
)

func BuildProfileObject(acc *Account, profileID string, season int) map[string]any {
	EnsureDefaultCosmetics(acc)
	if season <= 0 {
		season = 28
	}
	now := NowISO()
	rev := acc.revisionFor(profileID)

	items := map[string]any{}
	stats := map[string]any{"attributes": map[string]any{}}

	switch profileID {
	case "athena":
		for id, st := range acc.Items {
			if strings.HasPrefix(st.TemplateID, "HomebaseBanner") {
				continue
			}
			variants := make([]map[string]any, 0, len(st.Variants))
			for _, v := range st.Variants {
				owned := v.Owned
				if len(owned) == 0 && v.Active != "" {
					owned = []string{v.Active}
				}
				variants = append(variants, map[string]any{
					"channel": v.Channel,
					"active":  v.Active,
					"owned":   owned,
				})
			}
			items[id] = map[string]any{
				"templateId": st.TemplateID,
				"attributes": map[string]any{
					"max_level_bonus": 0,
					"level":           1,
					"item_seen":       st.Seen,
					"xp":              0,
					"variants":        variants,
					"favorite":        st.Favorite,
					"archived":        st.Archived,
				},
				"quantity": 1,
			}
		}

		for lid, lo := range acc.Loadouts {
			slotsObj := map[string]any{}
			for slotName, vals := range lo.Slots {
				activeVars := []any{}
				if av, ok := lo.ActiveVariant[slotName]; ok && len(av) > 0 {
					varList := make([]map[string]any, 0, len(av))
					for _, v := range av {
						varList = append(varList, map[string]any{
							"channel": v.Channel,
							"active":  v.Active,
						})
					}
					activeVars = append(activeVars, map[string]any{"variants": varList})
				} else {
					for range vals {
						activeVars = append(activeVars, map[string]any{"variants": []any{}})
					}
				}
				slotsObj[slotName] = map[string]any{
					"items":          vals,
					"activeVariants": activeVars,
				}
			}
			items[lid] = map[string]any{
				"templateId": "CosmeticLocker:cosmeticlocker_athena",
				"attributes": map[string]any{
					"locker_slots_data": map[string]any{
						"slots": slotsObj,
					},
					"use_count":            1,
					"banner_icon_template": lo.BannerIcon,
					"banner_color_template": lo.BannerColor,
					"locker_name":          lo.Name,
					"item_seen":            false,
					"favorite":             false,
				},
				"quantity": 1,
			}
		}

		active := acc.ActiveLoadout()
		favChar := firstOrEmpty(active.Slots["Character"])
		favBack := firstOrEmpty(active.Slots["Backpack"])
		favPick := firstOrEmpty(active.Slots["Pickaxe"])
		favGlid := firstOrEmpty(active.Slots["Glider"])
		favCont := firstOrEmpty(active.Slots["SkyDiveContrail"])
		favLoad := firstOrEmpty(active.Slots["LoadingScreen"])
		favMus := firstOrEmpty(active.Slots["MusicPack"])

		stats = map[string]any{
			"attributes": map[string]any{
				"past_seasons":                []any{},
				"season_match_boost":          120,
				"loadouts":                    acc.LoadoutOrder,
				"last_applied_loadout":        acc.ActiveLoadoutID,
				"active_loadout_index":        0,
				"use_random_loadout":          acc.RandomLoadout,
				"rested_xp_overflow":          0,
				"mfa_reward_claimed":          true,
				"quest_manager":               map[string]any{"dailyLoginInterval": now, "dailyQuestRerolls": 1},
				"book_level":                  acc.Level,
				"season_num":                  season,
				"season_update":               1,
				"book_xp":                     acc.XP,
				"creative_dynamic_xp":         map[string]any{},
				"season":                      map[string]any{"numWins": acc.CrownWins, "numHighBracket": 10, "numLowBracket": 5},
				"battlestars":                 acc.BattleStars,
				"battlestars_season_total":    acc.BattleStars,
				"vote_data":                   map[string]any{},
				"lifetime_wins":               acc.CrownWins,
				"book_purchased":              true,
				"rested_xp_exchange":          1,
				"level":                       acc.Level,
				"rested_xp":                   204000,
				"rested_xp_mult":              4.4,
				"accountLevel":                acc.Level,
				"xp":                          acc.XP,
				"season_friend_match_boost":   40,
				"favorite_character":          favChar,
				"favorite_backpack":           favBack,
				"favorite_pickaxe":            favPick,
				"favorite_glider":             favGlid,
				"favorite_skydivecontrail":    favCont,
				"favorite_loadingscreen":      favLoad,
				"favorite_musicpack":          favMus,
				"favorite_dance":              active.Slots["Dance"],
				"favorite_itemwraps":          active.Slots["ItemWrap"],
				"banner_icon":                 active.BannerIcon,
				"banner_color":                active.BannerColor,
				"gold_currency":               acc.GoldBars,
			},
		}

	case "common_core":
		items["Currency:MtxPurchased"] = map[string]any{
			"templateId": "Currency:MtxPurchased",
			"attributes": map[string]any{"platform": acc.MtxPlatform},
			"quantity":   acc.VBucks,
		}
		for id, st := range acc.Items {
			if strings.HasPrefix(st.TemplateID, "HomebaseBanner") {
				items[id] = map[string]any{
					"templateId": st.TemplateID,
					"attributes": map[string]any{"item_seen": true},
					"quantity":   1,
				}
			}
		}
		stats = map[string]any{
			"attributes": map[string]any{
				"survey_data":               map[string]any{},
				"personal_offers":           map[string]any{},
				"intro_game_played":         true,
				"import_friends_claimed":    map[string]any{},
				"mtx_purchase_history":      map[string]any{"refundsUsed": 0, "refundCredits": 3, "purchases": []any{}},
				"undo_cooldowns":            []any{},
				"mtx_affiliate_set_time":    now,
				"inventory_limit_bonus":     0,
				"current_mtx_platform":      acc.MtxPlatform,
				"mtx_affiliate":             acc.AffiliateName,
				"weekly_purchases":          map[string]any{},
				"daily_purchases":           map[string]any{},
				"ban_history":               map[string]any{"banCount": map[string]any{}, "banTier": map[string]any{}},
				"in_app_purchases":          map[string]any{},
				"permissions":               []any{},
				"undo_timeout":              "min",
				"monthly_purchases":         map[string]any{},
				"allowed_to_send_gifts":     true,
				"mfa_enabled":               true,
				"allowed_to_receive_gifts":  acc.ReceiveGifts,
				"gift_history":              map[string]any{},
				"ban_status": map[string]any{
					"bRequiresUserAck": false,
					"banReasons":       []any{},
					"bBanHasStarted":   false,
					"banStartTimeUtc":  nil,
					"banDurationDays":  0,
					"additionalInfo":   "",
					"exploitProgramName": "",
					"competitiveBanReason": "None",
				},
			},
		}

	case "common_public":
		active := acc.ActiveLoadout()
		stats = map[string]any{
			"attributes": map[string]any{
				"banner_color":  active.BannerColor,
				"banner_icon":   active.BannerIcon,
				"homebase_name": acc.DisplayName,
			},
		}

	case "campaign":
		stats = map[string]any{
			"attributes": map[string]any{
				"node_costs":        map[string]any{},
				"mission_alert_redemption_record": map[string]any{"claimData": []any{}},
				"client_settings":   map[string]any{"pinnedQuestInstances": []any{}},
				"research_levels":   map[string]any{"fortitude": 1, "offense": 1, "resistance": 1, "technology": 1},
				"level":             1,
				"xp":                0,
				"homebase_name":     acc.DisplayName,
				"matches_played":    0,
			},
		}
	}

	return map[string]any{
		"_id":             acc.AccountID,
		"created":         "2024-01-01T00:00:00.000Z",
		"updated":         now,
		"rvn":             rev,
		"wipeNumber":      1,
		"accountId":       acc.AccountID,
		"profileId":       profileID,
		"version":         "nihon_fn_v1",
		"items":           items,
		"stats":           stats,
		"commandRevision": rev,
	}
}

func (acc *Account) revisionFor(profileID string) int {
	switch profileID {
	case "athena":
		if acc.AthenaRev < 1 {
			acc.AthenaRev = 1
		}
		return acc.AthenaRev
	case "common_core":
		if acc.CommonCoreRev < 1 {
			acc.CommonCoreRev = 1
		}
		return acc.CommonCoreRev
	case "common_public":
		if acc.CommonPublicRev < 1 {
			acc.CommonPublicRev = 1
		}
		return acc.CommonPublicRev
	case "campaign":
		if acc.CampaignRev < 1 {
			acc.CampaignRev = 1
		}
		return acc.CampaignRev
	default:
		return 1
	}
}

func (acc *Account) bumpRevision(profileID string) int {
	switch profileID {
	case "athena":
		acc.AthenaRev++
		return acc.AthenaRev
	case "common_core":
		acc.CommonCoreRev++
		return acc.CommonCoreRev
	case "common_public":
		acc.CommonPublicRev++
		return acc.CommonPublicRev
	case "campaign":
		acc.CampaignRev++
		return acc.CampaignRev
	default:
		return 2
	}
}

func ApplyMCPOperation(s *Store, acc *Account, profileID, operation string, body []byte, rvn int, season int) map[string]any {
	EnsureDefaultCosmetics(acc)
	baseRev := acc.revisionFor(profileID)
	mutated := false
	notifications := []any{}

	var payload map[string]any
	if len(body) > 0 {
		_ = json.Unmarshal(body, &payload)
	}
	if payload == nil {
		payload = map[string]any{}
	}

	switch operation {
	case "SetCosmeticLockerSlot":
		lockerItem, _ := payload["lockerItem"].(string)
		category, _ := payload["category"].(string)
		itemToSlot, _ := payload["itemToSlot"].(string)
		slotIndex := intFromAny(payload["slotIndex"], 0)
		variants := parseVariants(payload["variantUpdates"])
		acc.SetLockerSlot(lockerItem, category, itemToSlot, slotIndex, variants)
		mutated = true

	case "SetCosmeticLockerSlots":
		lockerItem, _ := payload["lockerItem"].(string)
		if reqs, ok := payload["loadoutData"].([]any); ok {
			for _, raw := range reqs {
				if m, ok := raw.(map[string]any); ok {
					cat, _ := m["category"].(string)
					item, _ := m["itemToSlot"].(string)
					idx := intFromAny(m["slotIndex"], 0)
					vars := parseVariants(m["variantUpdates"])
					acc.SetLockerSlot(lockerItem, cat, item, idx, vars)
					mutated = true
				}
			}
		}

	case "EquipBattleRoyaleCustomization":
		slotName, _ := payload["slotName"].(string)
		itemToSlot, _ := payload["itemToSlot"].(string)
		idx := intFromAny(payload["indexWithinSlot"], 0)
		vars := parseVariants(payload["variantUpdates"])
		acc.SetLockerSlot(acc.ActiveLoadoutID, slotName, itemToSlot, idx, vars)
		mutated = true

	case "BulkEquipBattleRoyaleCustomization":
		if list, ok := payload["loadoutData"].([]any); ok {
			for _, raw := range list {
				if m, ok := raw.(map[string]any); ok {
					slotName, _ := m["slotName"].(string)
					itemToSlot, _ := m["itemToSlot"].(string)
					idx := intFromAny(m["indexWithinSlot"], 0)
					vars := parseVariants(m["variantUpdates"])
					acc.SetLockerSlot(acc.ActiveLoadoutID, slotName, itemToSlot, idx, vars)
					mutated = true
				}
			}
		}

	case "SetCosmeticLockerBanner":
		lockerItem, _ := payload["lockerItem"].(string)
		lo := acc.Loadouts[lockerItem]
		if lo == nil {
			lo = acc.ActiveLoadout()
		}
		if icon, ok := payload["bannerIconTemplateName"].(string); ok && icon != "" {
			lo.BannerIcon = icon
		}
		if color, ok := payload["bannerColorTemplateName"].(string); ok && color != "" {
			lo.BannerColor = color
		}
		mutated = true

	case "SetBattleRoyaleBanner":
		lo := acc.ActiveLoadout()
		if icon, ok := payload["homebaseBannerIconId"].(string); ok && icon != "" {
			lo.BannerIcon = icon
		}
		if color, ok := payload["homebaseBannerColorId"].(string); ok && color != "" {
			lo.BannerColor = color
		}
		mutated = true

	case "SetCosmeticLockerName":
		lockerItem, _ := payload["lockerItem"].(string)
		name, _ := payload["name"].(string)
		lo := acc.Loadouts[lockerItem]
		if lo == nil {
			lo = acc.ActiveLoadout()
		}
		if name != "" {
			lo.Name = name
		}
		mutated = true

	case "CopyCosmeticLoadout":
		srcIdx := intFromAny(payload["sourceIndex"], 0)
		dstIdx := intFromAny(payload["targetIndex"], 0)
		optName, _ := payload["optNewNameForTarget"].(string)
		acc.CopyLoadout(srcIdx, dstIdx, optName)
		mutated = true

	case "DeleteCosmeticLoadout":
		idx := intFromAny(payload["index"], 0)
		acc.DeleteLoadout(idx)
		mutated = true

	case "SetRandomCosmeticLoadoutFlag":
		if v, ok := payload["random"].(bool); ok {
			acc.RandomLoadout = v
			mutated = true
		}

	case "SetItemFavoriteStatus":
		if id, ok := payload["targetItemId"].(string); ok && id != "" {
			fav, _ := payload["bFavorite"].(bool)
			st := acc.EnsureItem(id)
			st.Favorite = fav
			mutated = true
		}

	case "SetItemFavoriteStatusBatch":
		ids := stringSlice(payload["itemIds"])
		favs := boolSlice(payload["itemFavStatus"])
		for i, id := range ids {
			st := acc.EnsureItem(id)
			if i < len(favs) {
				st.Favorite = favs[i]
			}
		}
		mutated = true

	case "SetItemArchivedStatusBatch":
		ids := stringSlice(payload["itemIds"])
		archived, _ := payload["archived"].(bool)
		for _, id := range ids {
			st := acc.EnsureItem(id)
			st.Archived = archived
		}
		mutated = true

	case "MarkItemSeen":
		for _, id := range stringSlice(payload["itemIds"]) {
			st := acc.EnsureItem(id)
			st.Seen = true
		}
		mutated = true

	case "SetMtxPlatform":
		if plat, ok := payload["newPlatform"].(string); ok && plat != "" {
			acc.MtxPlatform = plat
			mutated = true
		}

	case "SetAffiliateName":
		if name, ok := payload["affiliateName"].(string); ok {
			acc.AffiliateName = name
			mutated = true
		}

	case "SetReceiveGiftsEnabled":
		if v, ok := payload["bReceiveGifts"].(bool); ok {
			acc.ReceiveGifts = v
			mutated = true
		}

	case "PurchaseCatalogEntry":
		offerID, _ := payload["offerId"].(string)
		price := intFromAny(payload["expectedTotalPrice"], 0)
		if price > 0 && acc.VBucks >= price {
			acc.VBucks -= price
		}
		if offerID != "" {
			granted := resolveOfferTemplateID(offerID)
			if granted != "" {
				acc.EnsureItem(granted)
				acc.bumpRevision("athena")
				notifications = append(notifications, map[string]any{
					"type":    "CatalogPurchase",
					"primary": true,
					"lootResult": map[string]any{
						"items": []map[string]any{
							{
								"itemType":    granted,
								"itemGuid":    granted,
								"itemProfile": "athena",
								"quantity":    1,
							},
						},
					},
				})
			}
		}
		mutated = true
	}

	newRev := baseRev
	if mutated {
		newRev = acc.bumpRevision(profileID)
		s.saveLocked()
	}

	changes := []any{}
	if rvn == -1 || rvn != newRev || mutated {
		changes = append(changes, map[string]any{
			"changeType": "fullProfileUpdate",
			"profile":    BuildProfileObject(acc, profileID, season),
		})
	}

	resp := map[string]any{
		"profileRevision":            newRev,
		"profileId":                  profileID,
		"profileChangesBaseRevision": baseRev,
		"profileChanges":             changes,
		"profileCommandRevision":     newRev,
		"serverTime":                 NowISO(),
		"responseVersion":            1,
	}
	if len(notifications) > 0 {
		resp["notifications"] = notifications
	}
	if operation == "PurchaseCatalogEntry" && profileID == "common_core" {
		resp["multiUpdate"] = []any{
			map[string]any{
				"profileRevision":            acc.revisionFor("athena"),
				"profileId":                  "athena",
				"profileChangesBaseRevision": acc.revisionFor("athena") - 1,
				"profileChanges": []any{
					map[string]any{
						"changeType": "fullProfileUpdate",
						"profile":    BuildProfileObject(acc, "athena", season),
					},
				},
				"profileCommandRevision": acc.revisionFor("athena"),
			},
		}
	}
	return resp
}

func resolveOfferTemplateID(offerID string) string {
	switch offerID {
	case "nihon_offer_renegade":
		return "AthenaCharacter:CID_028_Athena_Commando_F"
	case "nihon_offer_travis":
		return "AthenaCharacter:CID_703_Athena_Commando_M_Cyclone"
	case "nihon_offer_ikonik":
		return "AthenaCharacter:CID_313_Athena_Commando_M_KpopFashion"
	case "nihon_offer_starwand":
		return "AthenaPickaxe:Pickaxe_ID_294_Candycorn"
	case "nihon_offer_scenario":
		return "AthenaDance:EID_KPopDance03"
	case "nihon_offer_griddy":
		return "AthenaDance:EID_Griddy"
	default:
		if strings.Contains(offerID, ":") {
			return offerID
		}
		return ""
	}
}

func firstOrEmpty(list []string) string {
	if len(list) > 0 {
		return list[0]
	}
	return ""
}

func intFromAny(v any, def int) int {
	switch x := v.(type) {
	case float64:
		return int(x)
	case int:
		return x
	default:
		return def
	}
}

func stringSlice(v any) []string {
	arr, ok := v.([]any)
	if !ok {
		return nil
	}
	out := make([]string, 0, len(arr))
	for _, item := range arr {
		if s, ok := item.(string); ok {
			out = append(out, s)
		}
	}
	return out
}

func boolSlice(v any) []bool {
	arr, ok := v.([]any)
	if !ok {
		return nil
	}
	out := make([]bool, 0, len(arr))
	for _, item := range arr {
		if b, ok := item.(bool); ok {
			out = append(out, b)
		}
	}
	return out
}

func parseVariants(v any) []VariantEntry {
	arr, ok := v.([]any)
	if !ok {
		return nil
	}
	out := make([]VariantEntry, 0, len(arr))
	for _, item := range arr {
		m, ok := item.(map[string]any)
		if !ok {
			continue
		}
		ch, _ := m["channel"].(string)
		act, _ := m["active"].(string)
		if ch != "" {
			out = append(out, VariantEntry{
				Channel: ch,
				Active:  act,
				Owned:   []string{act},
			})
		}
	}
	return out
}
