package routes

import "time"

type toyBoxItem struct {
	ID    int  `json:"id"`
	Free  bool `json:"free"`
	Level int  `json:"level"`
}

type shoppySaleItem struct {
	ID               int    `json:"id"`
	PriceInCoins     int    `json:"priceInCoins"`
	PriceInTickets   int    `json:"priceInTickets"`
	SalePriceInCoins int    `json:"salePriceInCoins"`
	Rarity           string `json:"rarity"`
}

type shoppySale struct {
	Name                       string           `json:"name"`
	StartTimeInMillisFromEpoch int64            `json:"startTimeInMillisFromEpoch"`
	EndTimeInMillisFromEpoch   int64            `json:"endTimeInMillisFromEpoch"`
	Items                      []shoppySaleItem `json:"items"`
}

type shoppyFeaturedItem struct {
	ID             int    `json:"id"`
	PriceInCoins   int    `json:"priceInCoins"`
	PriceInTickets int    `json:"priceInTickets"`
	Rarity         string `json:"rarity"`
}

type shoppyItemSet struct {
	Name                       string               `json:"name"`
	StartTimeInMillisFromEpoch int64                `json:"startTimeInMillisFromEpoch"`
	EndTimeInMillisFromEpoch   int64                `json:"endTimeInMillisFromEpoch"`
	Featured                   []shoppyFeaturedItem `json:"featured"`
	Bundles                    []shoppyFeaturedItem `json:"bundles"`
	Sale                       *shoppySale          `json:"sale,omitempty"`
}

func buildToyBoxItems() []toyBoxItem {
	items := make([]toyBoxItem, 0, 100)
	for lvl := 1; lvl <= 100; lvl++ {
		items = append(items, toyBoxItem{
			ID:    lvl,
			Free:  lvl%3 == 1,
			Level: lvl,
		})
	}
	return items
}

func buildShoppyPayload() map[string]any {
	now := time.Now().UTC()
	startMs := now.Add(-7 * 24 * time.Hour).UnixMilli()
	endMs := now.Add(365 * 24 * time.Hour).UnixMilli()

	return map[string]any{
		"itemSets": []shoppyItemSet{
			{
				Name:                       "Nihon Featured Shop",
				StartTimeInMillisFromEpoch: startMs,
				EndTimeInMillisFromEpoch:   endMs,
				Featured: []shoppyFeaturedItem{
					{ID: 655, PriceInCoins: 100, PriceInTickets: 100, Rarity: "Legendary"},
					{ID: 656, PriceInCoins: 100, PriceInTickets: 100, Rarity: "Epic"},
					{ID: 657, PriceInCoins: 100, PriceInTickets: 100, Rarity: "Rare"},
					{ID: 658, PriceInCoins: 100, PriceInTickets: 100, Rarity: "Basic"},
				},
				Bundles: []shoppyFeaturedItem{
					{ID: 650, PriceInCoins: 250, PriceInTickets: 250, Rarity: "Legendary"},
					{ID: 651, PriceInCoins: 250, PriceInTickets: 250, Rarity: "Epic"},
				},
				Sale: &shoppySale{
					Name:                       "Nihon Sale",
					StartTimeInMillisFromEpoch: startMs,
					EndTimeInMillisFromEpoch:   endMs,
					Items: []shoppySaleItem{
						{ID: 640, PriceInCoins: 200, PriceInTickets: 200, SalePriceInCoins: 100, Rarity: "Rare"},
						{ID: 641, PriceInCoins: 200, PriceInTickets: 200, SalePriceInCoins: 100, Rarity: "Epic"},
					},
				},
			},
		},
	}
}

func handleStore(q *request) (string, string, bool) {
	switch q.p {
	case "/toy-boxes/current":
		now := time.Now().UTC()
		q.send(map[string]any{
			"id":                         1,
			"displayName":                "Nihon Toy Box",
			"startTimeInMillisFromEpoch": now.Add(-30 * 24 * time.Hour).UnixMilli(),
			"endTimeInMillisFromEpoch":   now.Add(365 * 24 * time.Hour).UnixMilli(),
			"items":                      buildToyBoxItems(),
		})
		return "GET /toy-boxes/current", "ProjectPlaytime ToyBox", true

	case "/shoppy":
		q.send(buildShoppyPayload())
		return "GET /shoppy", "ProjectPlaytime Shop", true
	}
	return "", "", false
}
