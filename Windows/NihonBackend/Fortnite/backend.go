package fortnite

import (
	"net/http"

	"nihon/backend/Fortnite/profile"
	"nihon/backend/Fortnite/responses"
	"nihon/backend/Fortnite/routes"
)

type EndpointDef = profile.EndpointDef

type Backend struct {
	Store *profile.Store
}

func NewBackend() *Backend {
	return &Backend{
		Store: profile.NewStore(),
	}
}

func (b *Backend) SetBoundAddr(addr string) {
	b.Store.SetBoundAddr(addr)
}

func (b *Backend) RouteHTTP(w http.ResponseWriter, r *http.Request) (catalogKey, category string, handled bool) {
	return routes.RouteHTTP(b.Store, w, r)
}

func (b *Backend) HandleMatchmakerWS(w http.ResponseWriter, r *http.Request) {
	responses.HandleMatchmakerWS(b.Store, w, r)
}

func (b *Backend) HandleXMPPWS(w http.ResponseWriter, r *http.Request) {
	responses.HandleXMPPWS(b.Store, w, r)
}

func EndpointsCatalog() []EndpointDef {
	return profile.EndpointsCatalog()
}
