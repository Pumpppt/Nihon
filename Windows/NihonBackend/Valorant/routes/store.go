package routes

import (
	"encoding/json"
	"fmt"
	"net/http"
	"os"
	"strings"

	"nihon/backend/Valorant/catalog"
	"nihon/backend/Valorant/state"
)

func buildWalletBalances(vp, rad, kc int, clientVer string) map[string]int {
	if strings.HasPrefix(clientVer, "release-01.08") {
		return map[string]int{
			catalog.CurrencyVP:        vp,
			catalog.CurrencyRadianite: rad,
		}
	}
	return map[string]int{
		catalog.CurrencyVP:        vp,
		catalog.CurrencyRadianite: rad,
		catalog.CurrencyKC:        kc,
	}
}

func handleStore(s *state.State, w http.ResponseWriter, r *http.Request, p string) (string, string, bool) {
	switch {
	case strings.HasPrefix(p, "/store/v1/wallet/"):
		s.Mu.RLock()
		vp, rad, kc, clientVer := s.VP, s.Radianite, s.KingdomCredits, s.Version
		s.Mu.RUnlock()
		state.WriteJSON(w, http.StatusOK, map[string]any{
			"Balances": buildWalletBalances(vp, rad, kc, clientVer),
		})
		return "GET /store/v1/wallet/{puuid}", "Valorant Store", true

	case strings.HasPrefix(p, "/store/v1/entitlements/"):
		parts := strings.Split(strings.TrimPrefix(p, "/store/v1/entitlements/"), "/")
		itemTypeID := ""
		if len(parts) >= 2 {
			itemTypeID = parts[1]
		}
		s.Mu.RLock()
		extra := append([]string(nil), s.OwnedItems[itemTypeID]...)
		unlockAll := s.UnlockAll
		clientVer := s.Version
		s.Mu.RUnlock()
		var entitlements []map[string]any
		if unlockAll {
			entitlements = catalog.BuildEntitlementsForVersion(itemTypeID, extra, clientVer)
		} else {
			entitlements = make([]map[string]any, 0, len(extra))
			for _, id := range extra {
				entry := map[string]any{
					"TypeID": catalog.EntitlementTypePermanent,
					"ItemID": id,
				}
				if itemTypeID == catalog.ItemTypeGunBuddies {
					entry["InstanceID"] = id
				}
				entitlements = append(entitlements, entry)
			}
		}
		if os.Getenv("NIHON_STORE_TRACE") == "1" || os.Getenv("NIHON_CHAT_TRACE") == "1" {
			sample := ""
			if len(entitlements) > 0 {
				if sb, err := json.Marshal(entitlements[0]); err == nil {
					sample = string(sb)
				}
			}
			fmt.Printf("[STORE] %s %s ver=%s itemTypeID=%s unlockAll=%v count=%d sample=%s\n", r.Method, r.URL.Path, clientVer, itemTypeID, unlockAll, len(entitlements), sample)
		}
		state.WriteJSON(w, http.StatusOK, map[string]any{
			"ItemTypeID":   itemTypeID,
			"Entitlements": entitlements,
			"EntitlementsByTypes": []map[string]any{
				{
					"ItemTypeID":   itemTypeID,
					"Entitlements": entitlements,
				},
			},
		})
		return "GET /store/v1/entitlements/{puuid}", "Valorant Store", true

	case strings.HasPrefix(p, "/store/v2/storefront/"), strings.HasPrefix(p, "/store/v3/storefront/"):
		state.WriteJSON(w, http.StatusOK, catalog.BuildStorefront())
		return "GET /store/v2/storefront/{puuid}", "Valorant Store", true

	case strings.HasPrefix(p, "/store/v1/offers"):
		state.WriteJSON(w, http.StatusOK, catalog.BuildStoreOffers())
		return "GET /store/v1/offers/", "Valorant Store", true

	case strings.HasPrefix(p, "/store/v1/bundles/") && strings.HasSuffix(p, "/order"):
		granted := []map[string]any{}
		s.Mu.Lock()
		for _, o := range catalog.AllStoreOffers() {
			s.OwnedItems[o.ItemTypeID] = append(s.OwnedItems[o.ItemTypeID], o.ItemID)
			granted = append(granted, map[string]any{
				"TypeID":     catalog.EntitlementTypePermanent,
				"ItemTypeID": o.ItemTypeID,
				"ItemID":     o.ItemID,
				"InstanceID": o.ItemID,
			})
		}
		vp, rad, kc, clientVer := s.VP, s.Radianite, s.KingdomCredits, s.Version
		s.Mu.Unlock()
		s.Save()
		state.WriteJSON(w, http.StatusOK, map[string]any{
			"Status":       "OK",
			"Entitlements": granted,
			"Wallet": map[string]any{
				"Balances": buildWalletBalances(vp, rad, kc, clientVer),
			},
		})
		return "POST /store/v1/bundles/{id}/order", "Valorant Store", true

	case strings.HasPrefix(p, "/store/v1/order/"), strings.HasPrefix(p, "/store/v2/order/"), p == "/store/v1/order":
		var body map[string]any
		_ = json.NewDecoder(r.Body).Decode(&body)
		offerID, _ := body["OfferID"].(string)
		granted := []map[string]any{}
		s.Mu.Lock()
		if offerID != "" {
			for _, o := range catalog.AllStoreOffers() {
				if o.OfferID == offerID {
					s.OwnedItems[o.ItemTypeID] = append(s.OwnedItems[o.ItemTypeID], o.ItemID)
					if s.VP >= o.CostVP {
						s.VP -= o.CostVP
					}
					granted = append(granted, map[string]any{
						"TypeID":     catalog.EntitlementTypePermanent,
						"ItemTypeID": o.ItemTypeID,
						"ItemID":     o.ItemID,
						"InstanceID": o.ItemID,
					})
					break
				}
			}
		}
		vp, rad, kc, clientVer := s.VP, s.Radianite, s.KingdomCredits, s.Version
		s.Mu.Unlock()
		s.Save()
		state.WriteJSON(w, http.StatusOK, map[string]any{
			"Status":       "OK",
			"Entitlements": granted,
			"Wallet": map[string]any{
				"Balances": buildWalletBalances(vp, rad, kc, clientVer),
			},
		})
		return "POST /store/v1/order/", "Valorant Store", true

	case strings.HasPrefix(p, "/cap/v1/"):
		state.WriteJSON(w, http.StatusOK, map[string]any{"entitlements": []any{}, "orders": []any{}})
		return "GET /cap/v1/", "Valorant CAP", true
	}
	return "", "", false
}
