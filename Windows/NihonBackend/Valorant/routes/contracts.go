package routes

import (
	"net/http"
	"strings"

	"nihon/backend/Valorant/catalog"
	"nihon/backend/Valorant/responses"
	"nihon/backend/Valorant/state"
)

func handleContracts(q *request) (string, string, bool) {
	p := q.p
	switch {
	case strings.HasPrefix(p, "/contracts/v1/contracts/"):
		if q.r.Method == http.MethodPost && strings.Contains(p, "/special/") {
			if id := after(p, "/special/"); id != "" {
				q.a = q.s.Update(q.a.PUUID, func(a *state.Account) { a.ActiveSpecialContract = id })
			}
		}
		q.send(catalog.PlayerContracts(q.a.PUUID, q.a.ActiveSpecialContract, legacy(q.a)))
		return "GET /contracts/v1/contracts/{puuid}", "Valorant Contracts", true

	case p == "/contract-definitions/v2/definitions/story":
		q.send(catalog.StoryPayload())
		return "GET " + p, "Valorant Contracts", true

	case p == "/contract-definitions/v2/definitions":
		q.send(catalog.Definitions(legacy(q.a)))
		return "GET " + p, "Valorant Contracts", true

	case strings.HasPrefix(p, "/contract-definitions/"):
		responses.Write(q.w, http.StatusOK, "contracts/item-upgrades.json", nil)
		return "GET /contract-definitions/v2/item-upgrades", "Valorant Contracts", true
	}
	return "", "", false
}
