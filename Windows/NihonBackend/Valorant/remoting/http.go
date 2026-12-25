package remoting

import (
	"net/http"
	"strings"
	"sync"

	"nihon/backend/Valorant/responses"
	"nihon/backend/Valorant/routes"
	"nihon/backend/Valorant/state"
)

var table = sync.OnceValue(func() responses.Table { return responses.LoadTable("tables/client.json") })

// call is one request from the game to the local Riot Client.
type call struct {
	srv *Server
	w   http.ResponseWriter
	r   *http.Request
	p   string
	id  identity
}

func (c *call) send(payload any) (int, bool) {
	responses.JSON(c.w, http.StatusOK, payload)
	return http.StatusOK, true
}

func (c *call) noContent() (int, bool) {
	c.w.WriteHeader(http.StatusNoContent)
	return http.StatusNoContent, true
}

func (c *call) vars() map[string]any {
	v := c.srv.State.Vars(c.id.account, c.r, c.srv.port)
	userinfo := responses.Render("auth/userinfo.json", v)
	v["USERINFOTEXT"] = string(userinfo)
	v["USERINFOJWT"] = userinfoToken(userinfo)
	v["PREFKEY"] = strings.TrimPrefix(c.p, "/player-preferences/v1/data-json/")
	return v
}

func (srv *Server) handleHTTP(w http.ResponseWriter, r *http.Request) (int, bool) {
	p := r.URL.Path
	a := srv.State.Observe(srv.CallerPUUID(r), r)
	c := &call{srv: srv, w: w, r: r, p: p, id: srv.profile(a.PUUID)}
	for _, handle := range []func(*call) (int, bool, bool){handleAccount, handleSocial, handleChat, handlePreferences} {
		if status, handled, ok := handle(c); ok {
			return status, handled
		}
	}
	if route, ok := table().Match(p); ok {
		responses.Write(w, route.Status, route.File, c.vars())
		return route.Status, true
	}
	r.Header.Set(routes.CallerHeader, a.PUUID)
	if _, _, ok := routes.RouteHTTP(srv.State, w, r); ok {
		return http.StatusOK, true
	}
	// Anything else is accepted, so the client carries on.
	responses.JSON(w, http.StatusOK, map[string]any{})
	return http.StatusOK, false
}

func userinfoToken(userinfo []byte) string {
	claims := map[string]any{}
	_ = jsonDecode(userinfo, &claims)
	return state.MakeFakeJWT(claims)
}
