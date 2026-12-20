package profile

import (
	"fmt"
	"math/rand"
	"time"

	"nihon/backend/RocketLeague/config"
)

type StandardShop struct {
	ID        int    `json:"ID"`
	Name      string `json:"Name"`
	Title     string `json:"Title"`
	Type      string `json:"Type"`
	StartDate int64  `json:"StartDate"`
	EndDate   int64  `json:"EndDate"`
	LogoURL   string `json:"LogoURL"`
}

type DeliverableProduct struct {
	ID                string      `json:"ID"`
	Count             int         `json:"Count"`
	HashID            string      `json:"HashID,omitempty"`
	IsOwned           bool        `json:"IsOwned"`
	OwnedUntradeable  bool        `json:"bOwnedUntradeable"`
	IsInjectedProduct bool        `json:"bIsInjectedProduct"`
	Product           ProductItem `json:"Product"`
}

type ShopItemCost struct {
	ShopItemCostID int              `json:"ShopItemCostID"`
	Price          []CurrencyAmount `json:"Price"`
	StartDate      int64            `json:"StartDate"`
	EndDate        int64            `json:"EndDate"`
	DisplayTypeID  int              `json:"DisplayTypeID"`
}

type ShopItem struct {
	ShopItemID            int                  `json:"ShopItemID"`
	Purchasable           bool                 `json:"Purchasable"`
	PurchasedQuantity     int                  `json:"PurchasedQuantity"`
	MaxQuantityPerPlayer  int                  `json:"MaxQuantityPerPlayer"`
	StartDate             int64                `json:"StartDate"`
	EndDate               int64                `json:"EndDate"`
	DeliverableProducts   []DeliverableProduct `json:"DeliverableProducts"`
	DeliverableCurrencies []CurrencyAmount     `json:"DeliverableCurrencies"`
	Costs                 []ShopItemCost       `json:"Costs"`
	FeaturedCollections   []any                `json:"FeaturedCollections"`
	ShopItemLocations     []string             `json:"ShopItemLocations"`
	Title                 string               `json:"Title"`
	Description           string               `json:"Description"`
	Disclaimer            string               `json:"Disclaimer"`
	Attributes            []map[string]any     `json:"Attributes"`
	ImageURL              string               `json:"ImageURL"`

	ProductID int    `json:"ProductID,omitempty"`
	Category  string `json:"Category,omitempty"`
	Price     int    `json:"Price,omitempty"`
	Featured  bool   `json:"bFeatured,omitempty"`
	ShopID    int    `json:"ShopID,omitempty"`
}

type ShopCatalogue struct {
	ShopID    int        `json:"ShopID"`
	ShopItems []ShopItem `json:"ShopItems"`
}

type ShopCatalogueState struct {
	Shops      []StandardShop  `json:"Shops"`
	Catalogues []ShopCatalogue `json:"Catalogues"`
	Title      string          `json:"Title"`
	StartTime  int64           `json:"StartTime"`
	EndTime    int64           `json:"EndTime"`
	Seed       int64           `json:"Seed"`
}

type shopCandidate struct {
	ProductID int
	Name      string
	Category  string
	Price     int
	Paintable bool
}

var shopItemPool = []shopCandidate{

	{4284, "Fennec", "Body", 700, true},
	{23, "Octane", "Body", 800, true},
	{403, "Dominus", "Body", 1100, true},
	{22, "Breakout", "Body", 500, true},
	{1568, "Endo", "Body", 500, true},
	{404, "Takumi", "Body", 500, true},
	{2269, "Jager 619", "Body", 700, true},
	{2919, "Twinzer", "Body", 700, true},

	{5062, "Interstellar", "Black Market Decal", 2000, true},
	{2925, "Dissolver", "Black Market Decal", 2000, false},
	{5412, "Stipple Gait", "Black Market Decal", 2000, false},

	{1284, "Zomba", "Exotic Wheels", 1000, true},
	{1533, "Draco", "Exotic Wheels", 1000, true},
	{1581, "Cristiano", "Wheels", 300, true},
	{376, "Dieci", "Wheels", 700, true},
	{363, "Tunica", "Wheels", 500, true},
	{1480, "Apex", "Limited Wheels", 1200, true},
	{4094, "Emerald", "Limited Wheels", 1000, true},

	{32, "Standard", "Boost", 400, true},
	{35, "Flamethrower", "Boost", 400, true},
	{37, "Sparkles", "Boost", 500, true},
	{36, "Ion", "Boost", 400, true},
	{34, "Plasma", "Boost", 400, true},
	{33, "Thermal", "Boost", 400, true},
	{1623, "Gold Cap (Alpha Hat)", "Topper", 0, false},
	{652, "Halo", "Topper", 300, true},
	{2298, "Stegosaur", "Topper", 300, true},
	{3255, "Laser Wave III", "Trail", 300, true},
	{2704, "Luminous", "Trail", 300, true},

	{11001, "Season 25 Special #1", "Featured", 500, true},
	{11003, "Season 25 Special #2", "Featured", 600, true},
	{11004, "Season 25 Special #3", "Featured", 400, true},
	{11005, "Season 25 Special #4", "Featured", 700, true},
	{11006, "Season 25 Special #5", "Wheels", 500, true},
	{11007, "Season 25 Special #6", "Decal", 300, true},
	{11008, "Season 25 Special #7", "Boost", 400, true},
	{11009, "Season 25 Special #8", "Wheels", 600, true},
	{11010, "Season 25 Special #9", "Decal", 300, true},
	{11011, "Season 25 Special #10", "Goal Explosion", 1200, true},
	{11012, "Season 25 Special #11", "Wheels", 500, true},
	{11013, "Season 25 Special #12", "Boost", 400, true},
}

var paintNames = map[int]string{
	1:  "Crimson",
	2:  "Lime",
	3:  "Black",
	4:  "Sky Blue",
	5:  "Cobalt",
	6:  "Burnt Sienna",
	7:  "Forest Green",
	8:  "Purple",
	9:  "Pink",
	10: "Orange",
	11: "Grey",
	12: "Titanium White",
	13: "Saffron",
}

func BuildRandomizedShopCatalogue(seed int64) ShopCatalogueState {
	if seed == 0 {
		seed = time.Now().UTC().UnixNano()
	}
	rng := rand.New(rand.NewSource(seed))

	now := time.Now().UTC().Unix()
	start := now - 3600
	dailyEnd := now + 24*3600
	featuredEnd := now + 48*3600

	pool := make([]shopCandidate, len(shopItemPool))
	copy(pool, shopItemPool)
	rng.Shuffle(len(pool), func(i, j int) { pool[i], pool[j] = pool[j], pool[i] })

	makeShopItem := func(shopID, shopItemID int, c shopCandidate, endDate int64, featured bool) ShopItem {
		attrs := []map[string]any{}
		title := c.Name
		if c.Paintable && rng.Intn(100) < 75 {
			paints := []int{12, 12, 3, 1, 4, 5, 2, 7, 8, 9, 10, 11, 13}
			p := paints[rng.Intn(len(paints))]
			attrs = append(attrs, map[string]any{"Key": "Painted", "Value": fmt.Sprintf("%d", p)})
			if pname, ok := paintNames[p]; ok {
				title = fmt.Sprintf("%s (%s)", c.Name, pname)
			}
		}
		if rng.Intn(100) < 35 {
			certs := []int{11, 13, 12, 2, 1, 3}
			cert := certs[rng.Intn(len(certs))]
			attrs = append(attrs, map[string]any{"Key": "Certified", "Value": fmt.Sprintf("%d", cert)})
		}

		price := c.Price
		if price > 0 && featured && rng.Intn(100) < 30 {
			price = (price * 80 / 100 / 50) * 50
		}

		prod := ProductItem{
			ProductID:        c.ProductID,
			InstanceID:       fmt.Sprintf("%016x", uint64(0x30000000+shopItemID)),
			Attributes:       attrs,
			SeriesID:         0,
			AddedTimestamp:   now,
			UpdatedTimestamp: now,
			TradeHold:        -2,
		}

		return ShopItem{
			ShopItemID:           shopItemID,
			Purchasable:          true,
			PurchasedQuantity:    0,
			MaxQuantityPerPlayer: 1,
			StartDate:            start,
			EndDate:              endDate,
			DeliverableProducts: []DeliverableProduct{
				{
					ID:                prod.InstanceID,
					Count:             1,
					IsOwned:           false,
					OwnedUntradeable:  false,
					IsInjectedProduct: false,
					Product:           prod,
				},
			},
			DeliverableCurrencies: []CurrencyAmount{},
			Costs: []ShopItemCost{
				{
					ShopItemCostID: shopItemID,
					Price: []CurrencyAmount{
						{ID: config.CurrencyCredits, CurrencyID: config.CurrencyCredits, Amount: price},
					},
					StartDate:     start,
					EndDate:       endDate,
					DisplayTypeID: 0,
				},
			},
			FeaturedCollections: []any{},
			ShopItemLocations:   []string{},
			Title:               title,
			Description:         c.Category,
			Disclaimer:          "",
			Attributes:          attrs,
			ImageURL:            "",
			ProductID:           c.ProductID,
			Category:            c.Category,
			Price:               price,
			Featured:            featured,
			ShopID:              shopID,
		}
	}

	featuredItems := make([]ShopItem, 0, 8)
	idx := 0
	for i := 0; i < 8 && idx < len(pool); i++ {
		isFeat := i < 2
		end := dailyEnd
		if isFeat {
			end = featuredEnd
		}
		featuredItems = append(featuredItems, makeShopItem(1, 1001+i, pool[idx], end, isFeat))
		idx++
	}

	spotlightItems := make([]ShopItem, 0, 8)
	for i := 0; i < 8 && idx < len(pool); i++ {
		isFeat := i < 2
		end := dailyEnd
		if isFeat {
			end = featuredEnd
		}
		spotlightItems = append(spotlightItems, makeShopItem(2, 2001+i, pool[idx], end, isFeat))
		idx++
	}

	shops := []StandardShop{
		{ID: 1, Name: "Featured", Title: "Featured", Type: "Featured", StartDate: start, EndDate: featuredEnd, LogoURL: ""},
		{ID: 2, Name: "Nihon Spotlight", Title: "Nihon Spotlight", Type: "Featured", StartDate: start, EndDate: featuredEnd, LogoURL: ""},
	}

	catalogues := []ShopCatalogue{
		{ShopID: 1, ShopItems: featuredItems},
		{ShopID: 2, ShopItems: spotlightItems},
	}

	return ShopCatalogueState{
		Shops:      shops,
		Catalogues: catalogues,
		Title:      "Nihon Randomized Shop",
		StartTime:  start,
		EndTime:    dailyEnd,
		Seed:       seed,
	}
}

func DefaultShopCatalogue() ShopCatalogueState {
	return BuildRandomizedShopCatalogue(time.Now().UTC().UnixNano())
}

func (s *Store) RandomizeShop() {
	s.Mu.Lock()
	defer s.Mu.Unlock()
	nextSeed := time.Now().UTC().UnixNano()
	if nextSeed <= s.Shop.Seed {
		nextSeed = s.Shop.Seed + 1
	}
	s.Shop = BuildRandomizedShopCatalogue(nextSeed)
}

func (s *Store) AllShopItemsLocked() []ShopItem {
	var all []ShopItem
	for _, cat := range s.Shop.Catalogues {
		all = append(all, cat.ShopItems...)
	}
	return all
}
