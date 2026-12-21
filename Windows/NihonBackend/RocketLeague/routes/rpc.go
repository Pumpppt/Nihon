package routes

import (
	"encoding/json"
	"fmt"
	"strings"
	"time"

	"nihon/backend/RocketLeague/profile"
	"nihon/backend/RocketLeague/responses"
)

func DispatchPsyNetRPC(s *profile.Store, service string, reqBody []byte) map[string]any {
	norm := strings.TrimSpace(service)
	if idx := strings.IndexByte(norm, ' '); idx > 0 {
		norm = norm[:idx]
	}
	lower := strings.ToLower(norm)

	if strings.HasPrefix(lower, "party/") {
		return responses.HandlePartyRPC(s, "", norm, reqBody)
	}

	s.Mu.Lock()
	defer s.Mu.Unlock()

	switch {

	case strings.HasPrefix(lower, "products/getplayerproducts"):
		products := s.BuildAllProductsLocked()
		return map[string]any{
			"Result": map[string]any{
				"ProductData":    products,
				"RewardDrops":    []any{},
				"CurrencyDrops":  []any{},
				"ContainerDrops": []any{},
			},
		}

	case strings.HasPrefix(lower, "products/unlockproduct"), strings.HasPrefix(lower, "products/grantproduct"):
		var req struct {
			ProductID int `json:"ProductID"`
		}
		_ = json.Unmarshal(reqBody, &req)
		now := time.Now().UTC().Unix()
		item := profile.ProductItem{
			ProductID:        req.ProductID,
			InstanceID:       profile.RandomHex(8),
			Attributes:       []map[string]any{},
			AddedTimestamp:   now,
			UpdatedTimestamp: now,
			TradeHold:        -2,
		}
		if req.ProductID > 0 {
			s.CustomProducts = append(s.CustomProducts, item)
		}
		return map[string]any{
			"Result": map[string]any{
				"ProductData": []profile.ProductItem{item},
			},
		}

	case strings.HasPrefix(lower, "rocketpass/getplayerinfo"):
		rp := s.RocketPass
		return map[string]any{
			"Result": map[string]any{
				"RocketPassInfo": map[string]any{
					"TierLevel":    rp.Tier,
					"bOwnsPremium": rp.OwnsPremium,
					"XPMultiplier": rp.XPMultiplier,
				},
				"RocketPassStore": map[string]any{
					"Tiers":   rp.StoreTiers,
					"Bundles": rp.StoreBundles,
				},
				"PlayerRewards": map[string]any{
					"ID":          0,
					"ProductData": []any{},
					"RewardDrops": []any{},
				},
			},
		}

	case strings.HasPrefix(lower, "rocketpass/getrewardcontent"), strings.HasPrefix(lower, "rocketpass/gettiers"):
		var req struct {
			RocketPassID int `json:"RocketPassID"`
		}
		_ = json.Unmarshal(reqBody, &req)
		rp := s.RocketPass
		rpID := rp.PassID
		if req.RocketPassID > 0 {
			rpID = req.RocketPassID
		}
		return map[string]any{
			"Result": map[string]any{
				"RocketPassID":    rpID,
				"TierCap":         rp.MaxTier,
				"FreeMaxLevel":    rp.MaxTier,
				"PremiumMaxLevel": rp.MaxTier,
				"FreeRewards":     rp.FreeRewards,
				"PremiumRewards":  rp.PremiumRewards,
			},
		}

	case strings.HasPrefix(lower, "rocketpass/getplayerprestigerewards"):
		var req struct {
			RocketPassID int `json:"RocketPassID"`
		}
		_ = json.Unmarshal(reqBody, &req)
		rpID := s.RocketPass.PassID
		if req.RocketPassID > 0 {
			rpID = req.RocketPassID
		}
		return map[string]any{
			"Result": map[string]any{
				"RocketPassID":    rpID,
				"PrestigeRewards": s.RocketPass.PrestigeRewards,
			},
		}

	case strings.HasPrefix(lower, "rocketpass/purchasepremium"), strings.HasPrefix(lower, "rocketpass/purchasepass"):
		s.RocketPass.OwnsPremium = true
		return map[string]any{
			"Result": map[string]any{
				"bOwnsPremium": true,
				"TierLevel":    s.RocketPass.Tier,
				"Unlocks":      []any{},
				"PlayerRewards": map[string]any{
					"ID":          0,
					"ProductData": []any{},
					"RewardDrops": []any{},
				},
				"WalletCurrencies": s.WalletCurrenciesLocked(),
			},
		}

	case strings.HasPrefix(lower, "rocketpass/purchasetiers"):
		var req struct {
			PurchasableID int `json:"PurchasableID"`
			Tiers         int `json:"Tiers"`
		}
		_ = json.Unmarshal(reqBody, &req)
		add := req.Tiers
		if add <= 0 {
			for _, t := range s.RocketPass.StoreTiers {
				if t.PurchasableID == req.PurchasableID {
					add = t.Count
					break
				}
			}
		}
		if add <= 0 {
			add = 1
		}
		s.RocketPass.Tier += add
		return map[string]any{
			"Result": map[string]any{
				"TierLevel":        s.RocketPass.Tier,
				"Unlocks":          []any{},
				"WalletCurrencies": s.WalletCurrenciesLocked(),
			},
		}

	case strings.HasPrefix(lower, "shops/getstandardshops"):
		return map[string]any{
			"Result": map[string]any{
				"Shops": s.Shop.Shops,
			},
		}

	case strings.HasPrefix(lower, "shops/getshopcatalogue"), strings.HasPrefix(lower, "shops/getcatalogue"):
		var req struct {
			ShopIDs []int `json:"ShopIDs"`
		}
		_ = json.Unmarshal(reqBody, &req)

		var cats []profile.ShopCatalogue
		if len(req.ShopIDs) == 0 {
			cats = s.Shop.Catalogues
		} else {
			wanted := make(map[int]bool, len(req.ShopIDs))
			for _, id := range req.ShopIDs {
				wanted[id] = true
			}
			for _, c := range s.Shop.Catalogues {
				if wanted[c.ShopID] {
					cats = append(cats, c)
				}
			}
			if len(cats) == 0 {
				cats = s.Shop.Catalogues
			}
		}
		return map[string]any{
			"Result": map[string]any{
				"Catalogues": cats,
			},
		}

	case strings.HasPrefix(lower, "shops/getshopnotifications"):
		return map[string]any{
			"Result": map[string]any{
				"ShopNotifications": []any{},
			},
		}

	case strings.HasPrefix(lower, "shops/purchaseitemfromshop"), strings.HasPrefix(lower, "shops/purchaseitem"):
		var req struct {
			ShopID     int `json:"ShopID"`
			ShopItemID int `json:"ShopItemID"`
			CostID     int `json:"CostID"`
			Count      int `json:"Count"`
		}
		_ = json.Unmarshal(reqBody, &req)
		now := time.Now().UTC().Unix()
		var granted []profile.ProductItem

		for ci := range s.Shop.Catalogues {
			for ii := range s.Shop.Catalogues[ci].ShopItems {
				si := &s.Shop.Catalogues[ci].ShopItems[ii]
				if si.ShopItemID == req.ShopItemID || (req.ShopItemID == 0 && len(si.Costs) > 0 && si.Costs[0].ShopItemCostID == req.CostID) {
					si.PurchasedQuantity++
					if len(si.Costs) > 0 && len(si.Costs[0].Price) > 0 {
						cost := si.Costs[0].Price[0].Amount
						if cost > 0 && s.Cosmetics.Credits >= cost {
							s.Cosmetics.Credits -= cost
						}
					}
					for _, dp := range si.DeliverableProducts {
						item := profile.ProductItem{
							ProductID:        dp.Product.ProductID,
							InstanceID:       profile.RandomHex(8),
							Attributes:       dp.Product.Attributes,
							SeriesID:         dp.Product.SeriesID,
							AddedTimestamp:   now,
							UpdatedTimestamp: now,
							TradeHold:        -2,
						}
						s.CustomProducts = append(s.CustomProducts, item)
						granted = append(granted, item)
					}
					break
				}
			}
		}
		return map[string]any{
			"Result": map[string]any{
				"Products":   granted,
				"Drops":      granted,
				"Currencies": s.WalletCurrenciesLocked(),
			},
		}

	case strings.HasPrefix(lower, "shops/getplayerwallet"),
		strings.HasPrefix(lower, "microtransactions/getplayerwallet"),
		strings.HasPrefix(lower, "currency/getplayerwallet"),
		strings.HasPrefix(lower, "wallet/get"):
		return map[string]any{
			"Result": map[string]any{
				"Currencies": s.WalletCurrenciesLocked(),
			},
		}

	case strings.HasPrefix(lower, "microtransaction/getcatalog"):
		return map[string]any{
			"Result": map[string]any{
				"Catalog": []any{},
			},
		}

	case strings.HasPrefix(lower, "microtransaction/claimentitlements"):
		return map[string]any{
			"Result": map[string]any{
				"Products": []any{},
			},
		}

	case strings.HasPrefix(lower, "clubs/createclub"):
		var req struct {
			ClubName     string `json:"ClubName"`
			ClubTag      string `json:"ClubTag"`
			PrimaryColor int    `json:"PrimaryColor"`
			AccentColor  int    `json:"AccentColor"`
			Settings     struct {
				ClubName     string `json:"ClubName"`
				ClubTag      string `json:"ClubTag"`
				PrimaryColor int    `json:"PrimaryColor"`
				AccentColor  int    `json:"AccentColor"`
			} `json:"Settings"`
		}
		_ = json.Unmarshal(reqBody, &req)
		name := req.ClubName
		if name == "" {
			name = req.Settings.ClubName
		}
		if name == "" {
			name = "Nihon Club"
		}
		tag := req.ClubTag
		if tag == "" {
			tag = req.Settings.ClubTag
		}
		if tag == "" {
			tag = "NHN"
		}
		primary := req.PrimaryColor
		if primary == 0 && req.Settings.PrimaryColor != 0 {
			primary = req.Settings.PrimaryColor
		}
		accent := req.AccentColor
		if accent == 0 && req.Settings.AccentColor != 0 {
			accent = req.Settings.AccentColor
		}

		ownerID := fmt.Sprintf("Epic|%s|0", s.Profile.AccountID)
		now := time.Now().UTC().Unix()
		s.Club = &profile.ClubDetails{
			ClubID:          100001,
			ClubName:        name,
			ClubTag:         tag,
			PrimaryColor:    primary,
			AccentColor:     accent,
			OwnerPlayerID:   ownerID,
			MotD:            "",
			Verified:        false,
			LastUpdatedTime: now,
			EquippedTitle:   "",
			Badges:          []any{},
			Members: []profile.ClubMember{
				{
					PlayerID:       ownerID,
					EpicPlayerID:   s.Profile.AccountID,
					PlayerName:     s.Profile.DisplayName,
					EpicPlayerName: s.Profile.DisplayName,
					RoleID:         1,
				},
			},
		}
		return map[string]any{
			"Result": map[string]any{
				"ClubDetails": s.Club,
			},
		}

	case strings.HasPrefix(lower, "clubs/getplayerclubdetails"),
		strings.HasPrefix(lower, "clubs/getclubdetails"):
		if strings.HasPrefix(lower, "clubs/getclubdetailsbyids") {
			list := []*profile.ClubDetails{}
			if s.Club != nil {
				list = append(list, s.Club)
			}
			return map[string]any{
				"Result": map[string]any{
					"ClubDetails": list,
				},
			}
		}
		if s.Club == nil {
			return map[string]any{
				"Result": map[string]any{},
			}
		}
		return map[string]any{
			"Result": map[string]any{
				"ClubDetails": s.Club,
			},
		}

	case strings.HasPrefix(lower, "clubs/updateclub"):
		var req struct {
			ClubName      string  `json:"ClubName"`
			ClubTag       string  `json:"ClubTag"`
			PrimaryColor  *int    `json:"PrimaryColor"`
			AccentColor   *int    `json:"AccentColor"`
			EquippedTitle *string `json:"EquippedTitle"`
			Settings      struct {
				ClubName     string `json:"ClubName"`
				ClubTag      string `json:"ClubTag"`
				PrimaryColor *int   `json:"PrimaryColor"`
				AccentColor  *int   `json:"AccentColor"`
			} `json:"Settings"`
		}
		_ = json.Unmarshal(reqBody, &req)
		if s.Club != nil {
			if req.ClubName != "" {
				s.Club.ClubName = req.ClubName
			} else if req.Settings.ClubName != "" {
				s.Club.ClubName = req.Settings.ClubName
			}
			if req.ClubTag != "" {
				s.Club.ClubTag = req.ClubTag
			} else if req.Settings.ClubTag != "" {
				s.Club.ClubTag = req.Settings.ClubTag
			}
			if req.PrimaryColor != nil {
				s.Club.PrimaryColor = *req.PrimaryColor
			} else if req.Settings.PrimaryColor != nil {
				s.Club.PrimaryColor = *req.Settings.PrimaryColor
			}
			if req.AccentColor != nil {
				s.Club.AccentColor = *req.AccentColor
			} else if req.Settings.AccentColor != nil {
				s.Club.AccentColor = *req.Settings.AccentColor
			}
			if req.EquippedTitle != nil {
				s.Club.EquippedTitle = *req.EquippedTitle
			}
			s.Club.LastUpdatedTime = time.Now().UTC().Unix()
			return map[string]any{
				"Result": map[string]any{
					"ClubDetails": s.Club,
				},
			}
		}
		return map[string]any{"Result": map[string]any{}}

	case strings.HasPrefix(lower, "clubs/setmotd"):
		var req struct {
			Text string `json:"Text"`
		}
		_ = json.Unmarshal(reqBody, &req)
		if s.Club != nil {
			s.Club.MotD = req.Text
			s.Club.LastUpdatedTime = time.Now().UTC().Unix()
			return map[string]any{
				"Result": map[string]any{
					"ClubDetails": s.Club,
				},
			}
		}
		return map[string]any{"Result": map[string]any{}}

	case strings.HasPrefix(lower, "clubs/leaveclub"):
		s.Club = nil
		return map[string]any{"Result": map[string]any{}}

	case strings.HasPrefix(lower, "clubs/getclubinvites"):
		return map[string]any{
			"Result": map[string]any{
				"ClubInvites": []any{},
			},
		}

	case strings.HasPrefix(lower, "clubs/getstats"):
		return map[string]any{
			"Result": map[string]any{
				"CareerStats":            []any{},
				"SeasonalStats":          []any{},
				"PreviousSeasonalBadges": []any{},
				"SeasonalTitles":         []any{},
			},
		}

	case strings.HasPrefix(lower, "clubs/getclubtitleinstances"):
		return map[string]any{
			"Result": map[string]any{
				"ClubTitles": []any{},
			},
		}

	case strings.HasPrefix(lower, "challenges/getchallengedefault"),
		strings.HasPrefix(lower, "challenges/getdefaultchallenges"),
		strings.HasPrefix(lower, "challenges/getactivechallenges"),
		strings.HasPrefix(lower, "challenges/defaultchallenges"),
		strings.HasPrefix(lower, "challenges/challengedefault"),
		strings.HasPrefix(lower, "challenges/default"),
		strings.HasPrefix(lower, "challenges/getdefault"),
		strings.HasPrefix(lower, "challenges/getchallenges"),
		strings.HasPrefix(lower, "challenges/sync"):
		return map[string]any{
			"Result": map[string]any{
				"Challenges": s.Challenges.Challenges,
				"Folders":    s.Challenges.Folders,
			},
		}

	case strings.HasPrefix(lower, "challenges/playerprogress"),
		strings.HasPrefix(lower, "challenges/getchallengeprogress"),
		strings.HasPrefix(lower, "challenges/getplayerprogress"):
		var req struct {
			PlayerID     string `json:"PlayerID"`
			ChallengeIDs []int  `json:"ChallengeIDs"`
		}
		_ = json.Unmarshal(reqBody, &req)
		accID := extractChallengeAccountID(s, req.PlayerID)
		progress := s.GetChallengeProgressLocked(accID, req.ChallengeIDs)
		return map[string]any{
			"Result": map[string]any{
				"ProgressData": progress,
			},
		}

	case strings.HasPrefix(lower, "challenges/collectreward"),
		strings.HasPrefix(lower, "challenges/requestreward"),
		strings.HasPrefix(lower, "challenges/claimreward"):
		var req struct {
			PlayerID    string `json:"PlayerID"`
			Id          int    `json:"Id"`
			ChallengeID int    `json:"ChallengeID"`
		}
		_ = json.Unmarshal(reqBody, &req)
		cid := req.Id
		if cid == 0 {
			cid = req.ChallengeID
		}
		accID := extractChallengeAccountID(s, req.PlayerID)
		prog, granted, xpGranted := s.ClaimChallengeRewardLocked(accID, cid)
		return map[string]any{
			"Result": map[string]any{
				"Id":               cid,
				"ProgressData":     []profile.ChallengeProgress{prog},
				"XP":               xpGranted,
				"ProductData":      granted,
				"Products":         granted,
				"Currencies":       s.WalletCurrenciesLocked(),
				"WalletCurrencies": s.WalletCurrenciesLocked(),
				"PlayerRewards": map[string]any{
					"ID":          cid,
					"ProductData": granted,
					"RewardDrops": granted,
				},
			},
		}

	case strings.HasPrefix(lower, "challenges/clearnewinfo"),
		strings.HasPrefix(lower, "challenges/availablereceived"),
		strings.HasPrefix(lower, "challenges/completereceived"):
		var req struct {
			PlayerID     string `json:"PlayerID"`
			ChallengeIDs []int  `json:"ChallengeIDs"`
		}
		_ = json.Unmarshal(reqBody, &req)
		accID := extractChallengeAccountID(s, req.PlayerID)
		s.ClearChallengeNewInfoLocked(accID, req.ChallengeIDs)
		return map[string]any{
			"Result": map[string]any{},
		}

	case strings.HasPrefix(lower, "challenges/setprogress"):
		var req struct {
			PlayerID    string `json:"PlayerID"`
			ChallengeID int    `json:"ChallengeID"`
			Count       int    `json:"Count"`
		}
		_ = json.Unmarshal(reqBody, &req)
		accID := extractChallengeAccountID(s, req.PlayerID)
		prog := s.SetChallengeProgressLocked(accID, req.ChallengeID, req.Count)
		return map[string]any{
			"Result": map[string]any{
				"ProgressData": []profile.ChallengeProgress{prog},
			},
		}

	case strings.HasPrefix(lower, "challenges/resetchallengeprogress"):
		var req struct {
			PlayerID    string `json:"PlayerID"`
			ChallengeID int    `json:"ChallengeID"`
		}
		_ = json.Unmarshal(reqBody, &req)
		accID := extractChallengeAccountID(s, req.PlayerID)
		s.ResetChallengeProgressLocked(accID, req.ChallengeID)
		return map[string]any{
			"Result": map[string]any{
				"ProgressData": s.GetChallengeProgressLocked(accID, nil),
			},
		}

	case strings.HasPrefix(lower, "challenges/resetallprogress"):
		var req struct {
			PlayerID string `json:"PlayerID"`
		}
		_ = json.Unmarshal(reqBody, &req)
		accID := extractChallengeAccountID(s, req.PlayerID)
		s.ResetChallengeProgressLocked(accID, 0)
		return map[string]any{
			"Result": map[string]any{
				"ProgressData": s.GetChallengeProgressLocked(accID, nil),
			},
		}

	case strings.HasPrefix(lower, "challenges/trainingcomplete"),
		strings.HasPrefix(lower, "challenges/tutorialcomplete"),
		strings.HasPrefix(lower, "challenges/ftegroupcomplete"),
		strings.HasPrefix(lower, "challenges/ftecheckpointcomplete"):
		var req struct {
			PlayerID string `json:"PlayerID"`
		}
		_ = json.Unmarshal(reqBody, &req)
		accID := extractChallengeAccountID(s, req.PlayerID)
		s.SetChallengeProgressLocked(accID, 4001, 1)
		s.SetChallengeProgressLocked(accID, 4002, 1)
		return map[string]any{
			"Result": map[string]any{
				"ProgressData": s.GetChallengeProgressLocked(accID, []int{4001, 4002}),
			},
		}

	case strings.HasPrefix(lower, "newspanels/sendinteractionevents"),
		strings.HasPrefix(lower, "news/sendinteractionevents"),
		strings.HasPrefix(lower, "communitynews/sendinteractionevents"),
		strings.HasPrefix(lower, "news/interaction"):
		return map[string]any{
			"Result": map[string]any{},
		}

	case strings.HasPrefix(lower, "newspanels/"),
		strings.HasPrefix(lower, "communitynews/"),
		strings.HasPrefix(lower, "news/getcommunitynews"),
		strings.HasPrefix(lower, "news/communitynews"),
		strings.HasPrefix(lower, "news/getnews"),
		strings.HasPrefix(lower, "news/getcontent"),
		strings.HasPrefix(lower, "news/community"),
		strings.HasPrefix(lower, "content/communitynews"),
		strings.HasPrefix(lower, "content/getnews"),
		strings.HasPrefix(lower, "blog/"):
		return map[string]any{
			"Result": map[string]any{
				"ContentItems": s.News.ContentItems,
			},
		}

	case strings.HasPrefix(lower, "players/getxp"):
		return map[string]any{
			"Result": map[string]any{
				"TotalXP":       250000,
				"XPLevel":       25,
				"Level":         25,
				"XPProgress":    5000,
				"XPToNextLevel": 20000,
				"TitleID":       "",
			},
		}

	case strings.HasPrefix(lower, "ads/getads"):
		return map[string]any{
			"Result": map[string]any{
				"Ads": []any{},
			},
		}

	case strings.HasPrefix(lower, "filters/filtercontent"):
		var req struct {
			Content []string `json:"Content"`
		}
		_ = json.Unmarshal(reqBody, &req)
		filtered := req.Content
		if filtered == nil {
			filtered = []string{}
		}
		return map[string]any{
			"Result": map[string]any{
				"FilteredContent": filtered,
			},
		}

	default:
		return map[string]any{
			"Result": map[string]any{},
		}
	}
}

func extractChallengeAccountID(s *profile.Store, raw string) string {
	raw = strings.TrimSpace(raw)
	if raw == "" {
		return s.Profile.AccountID
	}
	parts := strings.Split(raw, "|")
	if len(parts) >= 2 && strings.TrimSpace(parts[1]) != "" {
		return strings.TrimSpace(parts[1])
	}
	return raw
}
