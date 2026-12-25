package catalog

import (
	"encoding/json"
	"time"

	"nihon/backend/Valorant/responses"
)

type Offer struct {
	OfferID    string
	ItemTypeID string
	ItemID     string
	CostVP     int
}

func offers(name string) (out []Offer) {
	_ = json.Unmarshal(responses.Load("catalog/offers/"+name+".json"), &out)
	return out
}

func AllOffers() []Offer { return concat(offers("featured"), offers("daily")) }

func StoreOffers() map[string]any {
	start := time.Now().UTC().Add(-24 * time.Hour).Format(time.RFC3339)
	list := []map[string]any{}
	for _, o := range AllOffers() {
		list = append(list, map[string]any{
			"OfferID": o.OfferID, "IsDirectPurchase": true, "StartDate": start,
			"Cost":    map[string]int{CurrencyVP: o.CostVP},
			"Rewards": []map[string]any{{"ItemTypeID": o.ItemTypeID, "ItemID": o.ItemID, "Quantity": 1}},
		})
	}
	return map[string]any{"Offers": list, "UpgradeCurrencyOffers": []any{}}
}

func Storefront() map[string]any {
	items := []map[string]any{}
	for _, o := range offers("featured") {
		items = append(items, map[string]any{
			"Item":      map[string]any{"ItemTypeID": o.ItemTypeID, "ItemID": o.ItemID, "Amount": 1},
			"BasePrice": o.CostVP, "CurrencyID": CurrencyVP, "DiscountPercent": 0.33,
			"DiscountedPrice": int(float64(o.CostVP) * 0.67), "IsPromoItem": false,
		})
	}
	bundle := map[string]any{
		"ID": FeaturedBundleAssetID, "DataAssetID": FeaturedBundleAssetID, "CurrencyID": CurrencyVP,
		"Items": items, "DurationRemainingInSeconds": 604800, "WholesaleOnly": false,
	}
	daily := []string{}
	for _, o := range offers("daily") {
		daily = append(daily, o.OfferID)
	}
	return map[string]any{
		"FeaturedBundle":   map[string]any{"Bundle": bundle, "Bundles": []any{bundle}, "BundleRemainingDurationInSeconds": 604800},
		"SkinsPanelLayout": map[string]any{"SingleItemOffers": daily, "SingleItemOffersRemainingDurationInSeconds": 86400},
	}
}
