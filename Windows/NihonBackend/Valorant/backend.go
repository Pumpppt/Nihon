package valorant

import (
	"net/http"

	"nihon/backend/Valorant/remoting"
	"nihon/backend/Valorant/routes"
	"nihon/backend/Valorant/state"
)

type EndpointDef = state.EndpointDef

type Backend struct {
	State    *state.State
	Remoting *remoting.Server
}

func NewBackend() *Backend {
	st := state.NewState()
	return &Backend{
		State:    st,
		Remoting: remoting.NewServer(st),
	}
}

func (b *Backend) RouteHTTP(w http.ResponseWriter, r *http.Request) (catalogKey, category string, handled bool) {
	r.Header.Set(routes.CallerHeader, b.Remoting.CallerPUUID(r))
	return routes.RouteHTTP(b.State, w, r)
}

func (b *Backend) StartRemotingServer(port int, onLog func(method, url string, status int, found bool)) (int, error) {
	return b.Remoting.Start(port, onLog)
}

func EndpointsCatalog() []EndpointDef {
	return state.EndpointsCatalog()
}
