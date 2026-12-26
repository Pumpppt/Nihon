package routes

import (
	"strconv"
	"strings"

	"nihon/backend/ProjectPlaytime/state"
)

func handleInventory(q *request) (string, string, bool) {
	switch {
	case q.p == "/users/inventory":
		unlockAll := q.s.UnlockAll()
		baseCache := q.s.BaseInventoryCache()
		var raw []byte
		q.s.WithAccount(q.key, func(a *state.Account) {
			raw = a.BuildInventoryJSON(unlockAll, baseCache)
		})
		q.sendRaw(raw)
		return "GET /users/inventory", "ProjectPlaytime Inventory", true

	case q.p == "/users/inventory-and-xp":
		var lvl map[string]any
		q.s.WithAccount(q.key, func(a *state.Account) {
			lvl = a.LevelPayload()
		})
		q.send(map[string]any{"ok": true, "level": lvl})
		return q.r.Method + " /users/inventory-and-xp", "ProjectPlaytime Migration", true

	case q.p == "/users/inventory/toy-box":
		var resp map[string]any
		q.s.WithAccount(q.key, func(a *state.Account) {
			a.ActivePremiumToyBox = true
			resp = a.LevelPayload()
		})
		q.send(resp)
		return q.r.Method + " /users/inventory/toy-box", "ProjectPlaytime ToyBox", true

	case strings.HasPrefix(q.p, "/users/inventory/item/"):
		idStr := strings.TrimPrefix(q.p, "/users/inventory/item/")
		if slash := strings.IndexByte(idStr, '/'); slash >= 0 {
			idStr = idStr[:slash]
		}
		itemID, _ := strconv.Atoi(idStr)
		currency := strings.ToLower(strings.TrimSpace(q.r.URL.Query().Get("currency")))

		var coins, tickets int
		q.s.WithAccount(q.key, func(a *state.Account) {
			if itemID > 0 {
				a.Inventory[itemID] = true
			}
			switch currency {
			case "coins", "playcoins":
				if a.Coins >= 100 {
					a.Coins -= 100
				}
			case "tickets":
				if a.Tickets >= 100 {
					a.Tickets -= 100
				}
			}
			coins = a.Coins
			tickets = a.Tickets
		})

		q.send(map[string]any{
			"ok":      true,
			"id":      itemID,
			"coins":   coins,
			"tickets": tickets,
		})
		return q.r.Method + " /users/inventory/item/{id}", "ProjectPlaytime Inventory", true
	}
	return "", "", false
}
