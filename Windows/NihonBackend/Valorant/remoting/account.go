package remoting

import (
	"net/http"

	"nihon/backend/Valorant/responses"
	"nihon/backend/Valorant/routes"
)

// handleAccount takes any name the client asks for.
func handleAccount(c *call) (int, bool, bool) {
	if c.p != "/player-account/aliases/v1/aliases" {
		return 0, false, false
	}
	file := "account/alias-list.json"
	if c.r.Method == http.MethodPost || c.r.Method == http.MethodPut {
		body := routes.Body(c.r)
		a := c.srv.State.Rename(c.id.puuid, routes.Str(body, "game_name", "gameName"), routes.Str(body, "tag_line", "tagLine"))
		c.id = c.srv.profile(a.PUUID)
		file = "account/alias-saved.json"
	}
	responses.Write(c.w, http.StatusOK, file, c.vars())
	return http.StatusOK, true, true
}
