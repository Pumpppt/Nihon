package projectplaytime

import (
	"net/http"

	"nihon/backend/ProjectPlaytime/responses"
	"nihon/backend/ProjectPlaytime/routes"
	"nihon/backend/ProjectPlaytime/state"
)

type EndpointDef = responses.EndpointDef

type Backend struct {
	State *state.State
}

func NewBackend() *Backend {
	return &Backend{State: state.NewState()}
}

func (b *Backend) SetUsername(name string) {
	b.State.SetActiveUsername(name)
}

func (b *Backend) SetUnlockAll(enabled bool) {
	b.State.SetUnlockAll(enabled)
}

func (b *Backend) RouteHTTP(w http.ResponseWriter, r *http.Request) (catalogKey, category string, handled bool) {
	return routes.RouteHTTP(b.State, w, r)
}

func EndpointsCatalog() []EndpointDef {
	return responses.EndpointsCatalog()
}
