package profile

import (
	"fmt"
	"time"

	"nihon/backend/RocketLeague/config"
)

type RocketPassRewardItem struct {
	Tier          int          `json:"Tier,omitempty"`
	Type          string       `json:"Type"`
	ID            int          `json:"ID"`
	SmallImage    string       `json:"SmallImage"`
	LargeImage    string       `json:"LargeImage"`
	Amount        int          `json:"Amount"`
	Name          string       `json:"Name"`
	LocalizedName string       `json:"LocalizedName"`
	CanBeTraded   bool         `json:"bCanBeTraded"`
	Tradehold     int          `json:"Tradehold"`
	ProductData   *ProductItem `json:"ProductData,omitempty"`
}

type RocketPassStoreBundle struct {
	PurchasableID        int    `json:"PurchasableID"`
	KeyCost              int    `json:"KeyCost"`
	OriginalKeyCost      int    `json:"OriginalKeyCost"`
	OriginalCurrencyCost int    `json:"OriginalCurrencyCost"`
	CurrencyID           int    `json:"CurrencyID"`
	CurrencyCost         int    `json:"CurrencyCost"`
	Tiers                int    `json:"Tiers"`
	Savings              int    `json:"Savings"`
	Image                string `json:"Image"`
	ImageURL             string `json:"ImageURL"`
}

type RocketPassStoreTier struct {
	PurchasableID        int `json:"PurchasableID"`
	Count                int `json:"Count"`
	Tiers                int `json:"Tiers"`
	CurrencyID           int `json:"CurrencyID"`
	CurrencyCost         int `json:"CurrencyCost"`
	OriginalCurrencyCost int `json:"OriginalCurrencyCost"`
	Savings              int `json:"Savings"`
}

type RocketPassState struct {
	PassID          int                     `json:"PassID"`
	SeasonName      string                  `json:"SeasonName"`
	Active          bool                    `json:"bActive"`
	OwnsPremium     bool                    `json:"bOwnsPremium"`
	Tier            int                     `json:"TierLevel"`
	MaxTier         int                     `json:"TierCap"`
	XPMultiplier    int                     `json:"XPMultiplier"`
	StartTime       int64                   `json:"StartTime"`
	EndTime         int64                   `json:"EndTime"`
	FreeRewards     []RocketPassRewardItem  `json:"FreeRewards"`
	PremiumRewards  []RocketPassRewardItem  `json:"PremiumRewards"`
	PrestigeRewards []RocketPassRewardItem  `json:"PrestigeRewards"`
	StoreTiers      []RocketPassStoreTier   `json:"Tiers"`
	StoreBundles    []RocketPassStoreBundle `json:"Bundles"`
}

var verifiedSeason25FreePIDs = []int{
	23, 22, 32, 33, 34, 35, 36, 37, 363, 376,
	403, 404, 652, 1284, 1480, 1533, 1568, 1581, 1623, 2269,
	2298, 2704, 2919, 2925, 3255, 4094, 4284, 5062, 5412, 11001,
	11003, 11004, 11005, 11006, 11007, 11008, 11009, 11010, 11011, 11012,
	11013, 11015, 11016, 11017, 11018, 11019, 11021, 11023, 11024, 11025,
	11026, 11027, 11028, 11029, 11030, 11031, 11038, 11039, 11041, 11042,
	11043, 11044, 11045, 11046, 11052, 11053, 11054, 11055, 11057, 11058,
}

var verifiedSeason25PremiumPIDs = []int{
	11059, 11062, 11064, 11065, 11066, 11067, 11068, 11069, 11070, 11071,
	11072, 11075, 11076, 11078, 11079, 11082, 11083, 11084, 11086, 11088,
	11091, 11092, 11093, 11094, 11095, 11096, 11098, 11099, 11100, 11101,
	11102, 11106, 11112, 11113, 11114, 11116, 11117, 11118, 11119, 11120,
	11121, 11122, 11123, 11124, 11125, 11126, 11129, 11130, 11132, 11134,
	11135, 11136, 11137, 11138, 11141, 11142, 11144, 11145, 11146, 11147,
	11148, 11149, 11151, 11153, 11154, 11155, 11156, 11157, 11158, 11159,
}

var verifiedSeason25PrestigePIDs = []int{
	11160, 11162, 11163, 11165, 11166, 11167, 11168, 11169, 11170, 11171,
	11172, 11173, 11174, 11175, 11176, 11177, 11178, 11179, 11180, 11181,
	11182, 11183, 11184, 11185, 11186, 11188, 11189, 11190, 11191, 11193,
}

func makeRPProductReward(tier int, pid int, attrs []map[string]any, now int64) RocketPassRewardItem {
	if attrs == nil {
		attrs = []map[string]any{}
	}
	return RocketPassRewardItem{
		Tier:          tier,
		Type:          "Product",
		ID:            pid,
		SmallImage:    "",
		LargeImage:    "",
		Amount:        1,
		Name:          "",
		LocalizedName: "",
		CanBeTraded:   false,
		Tradehold:     -2,
		ProductData: &ProductItem{
			ProductID:        pid,
			InstanceID:       fmt.Sprintf("%016x", uint64(0x20000000+tier*1000+pid)),
			Attributes:       attrs,
			SeriesID:         0,
			AddedTimestamp:   now,
			UpdatedTimestamp: now,
			TradeHold:        -2,
		},
	}
}

func makeRPCurrencyReward(tier int, amount int) RocketPassRewardItem {
	return RocketPassRewardItem{
		Tier:          tier,
		Type:          "Currency",
		ID:            config.CurrencyCredits,
		SmallImage:    "",
		LargeImage:    "",
		Amount:        amount,
		Name:          "Credits",
		LocalizedName: "Credits",
		CanBeTraded:   false,
		Tradehold:     -2,
	}
}

func DefaultRocketPass() RocketPassState {
	now := time.Now().UTC().Unix()
	free := make([]RocketPassRewardItem, 0, 70)
	prem := make([]RocketPassRewardItem, 0, 70)
	prestige := make([]RocketPassRewardItem, 0, 30)

	creditTiers := map[int]bool{
		12: true, 24: true, 36: true, 48: true, 60: true, 67: true,
	}

	for tier := 1; tier <= 70; tier++ {
		freePid := verifiedSeason25FreePIDs[(tier-1)%len(verifiedSeason25FreePIDs)]
		free = append(free, makeRPProductReward(tier, freePid, nil, now))

		if creditTiers[tier] {
			prem = append(prem, makeRPCurrencyReward(tier, 100))
		} else {
			premPid := verifiedSeason25PremiumPIDs[(tier-1)%len(verifiedSeason25PremiumPIDs)]
			prem = append(prem, makeRPProductReward(tier, premPid, nil, now))
		}
	}

	for i := 0; i < 30; i++ {
		tier := 71 + i
		pid := verifiedSeason25PrestigePIDs[i%len(verifiedSeason25PrestigePIDs)]
		paintID := (i % 13) + 1
		attrs := []map[string]any{
			{"Key": "Painted", "Value": fmt.Sprintf("%d", paintID)},
		}
		prestige = append(prestige, makeRPProductReward(tier, pid, attrs, now))
	}

	return RocketPassState{
		PassID:          config.CurrentRocketPassID,
		SeasonName:      "Season 25 Rocket Pass",
		Active:          true,
		OwnsPremium:     true,
		Tier:            70,
		MaxTier:         70,
		XPMultiplier:    80,
		StartTime:       config.CurrentRocketPassStartUnix,
		EndTime:         config.CurrentRocketPassEndUnix,
		FreeRewards:     free,
		PremiumRewards:  prem,
		PrestigeRewards: prestige,
		StoreTiers: []RocketPassStoreTier{
			{PurchasableID: 1, Count: 1, Tiers: 1, CurrencyID: config.CurrencyCredits, CurrencyCost: 200, OriginalCurrencyCost: 200, Savings: 0},
			{PurchasableID: 2, Count: 6, Tiers: 6, CurrencyID: config.CurrencyCredits, CurrencyCost: 1000, OriginalCurrencyCost: 1200, Savings: 17},
			{PurchasableID: 3, Count: 12, Tiers: 12, CurrencyID: config.CurrencyCredits, CurrencyCost: 2000, OriginalCurrencyCost: 2400, Savings: 17},
			{PurchasableID: 4, Count: 30, Tiers: 30, CurrencyID: config.CurrencyCredits, CurrencyCost: 4000, OriginalCurrencyCost: 6000, Savings: 33},
		},
		StoreBundles: []RocketPassStoreBundle{
			{
				PurchasableID:        100,
				CurrencyID:           config.CurrencyCredits,
				CurrencyCost:         1000,
				OriginalCurrencyCost: 1000,
				Tiers:                0,
				Savings:              0,
				ImageURL:             "https://rl-cdn.psyonix.com/RocketPass/Images/S25/S25_UpsellAsset_Upsell_EUNxcjmHgY6EPZmS.jpg",
			},
			{
				PurchasableID:        101,
				CurrencyID:           config.CurrencyCredits,
				CurrencyCost:         2000,
				OriginalCurrencyCost: 3400,
				Tiers:                12,
				Savings:              41,
				ImageURL:             "https://rl-cdn.psyonix.com/RocketPass/Images/S25/S25_UpsellAsset_BundleUpsell_d-xYPyWckB.jpg",
			},
		},
	}
}
