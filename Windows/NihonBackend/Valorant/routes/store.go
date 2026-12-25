package routes

import (
	"strings"

	"nihon/backend/Valorant/catalog"
	"nihon/backend/Valorant/state"
)

func legacy(a state.Account) bool { return strings.HasPrefix(a.Version, state.Defaults().LegacyPrefix) }

func wallet(a state.Account) map[string]int {
	out := map[string]int{catalog.CurrencyVP: a.VP, catalog.CurrencyRadianite: a.Radianite}
	if !legacy(a) {
		out[catalog.CurrencyKC] = a.KingdomCredits
	}
	return out
}

func handleStore(q *request) (string, string, bool) {
	p := q.p
	switch {
	case strings.HasPrefix(p, "/store/v1/wallet/"):
		q.send(map[string]any{"Balances": wallet(q.a)})
		return "GET /store/v1/wallet/{puuid}", "Valorant Store", true

	case strings.HasPrefix(p, "/store/v1/entitlements/"):
		_, itemType, _ := strings.Cut(after(p, "/entitlements/"), "/")
		list := catalog.Entitlements(itemType, q.a.OwnedItems[itemType], legacy(q.a))
		byType := map[string]any{"ItemTypeID": itemType, "Entitlements": list}
		q.send(map[string]any{"ItemTypeID": itemType, "Entitlements": list, "EntitlementsByTypes": []any{byType}})
		return "GET /store/v1/entitlements/{puuid}", "Valorant Store", true

	case strings.HasPrefix(p, "/store/v2/storefront/"), strings.HasPrefix(p, "/store/v3/storefront/"):
		q.send(catalog.Storefront())
		return "GET /store/v2/storefront/{puuid}", "Valorant Store", true

	case strings.HasPrefix(p, "/store/v1/offers"):
		q.send(catalog.StoreOffers())
		return "GET /store/v1/offers/", "Valorant Store", true

	case strings.HasPrefix(p, "/store/v1/bundles/") && strings.HasSuffix(p, "/order"):
		q.buy(catalog.AllOffers(), false)
		return "POST /store/v1/bundles/{id}/order", "Valorant Store", true

	case strings.HasPrefix(p, "/store/v1/order"), strings.HasPrefix(p, "/store/v2/order/"):
		q.buy(requested(Body(q.r)), true)
		return "POST /store/v1/order/", "Valorant Store", true
	}
	return "", "", false
}

// requested turns an order into offers. Unknown offers are accepted as sent.
func requested(body map[string]any) []catalog.Offer {
	id := Str(body, "OfferID", "offerID", "offerId")
	for _, o := range catalog.AllOffers() {
		if o.OfferID == id {
			return []catalog.Offer{o}
		}
	}
	item := Str(body, "ItemID", "itemID")
	if item == "" {
		item = id
	}
	if item == "" {
		return nil
	}
	return []catalog.Offer{{OfferID: id, ItemTypeID: Str(body, "ItemTypeID", "itemTypeID"), ItemID: item}}
}

func (q *request) buy(offers []catalog.Offer, charge bool) {
	granted := []map[string]any{}
	a := q.s.Update(q.a.PUUID, func(a *state.Account) {
		for _, o := range offers {
			a.OwnedItems[o.ItemTypeID] = append(a.OwnedItems[o.ItemTypeID], o.ItemID)
			if charge {
				a.VP = max(a.VP-o.CostVP, 0)
			}
			granted = append(granted, map[string]any{
				"TypeID": catalog.EntitlementTypePermanent, "ItemTypeID": o.ItemTypeID,
				"ItemID": o.ItemID, "InstanceID": o.ItemID,
			})
		}
	})
	q.send(map[string]any{"Status": "OK", "Entitlements": granted, "Wallet": map[string]any{"Balances": wallet(a)}})
}
