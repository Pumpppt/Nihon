package rocketleague

import (
	"net/http"

	"nihon/backend/RocketLeague/profile"
	"nihon/backend/RocketLeague/responses"
	"nihon/backend/RocketLeague/routes"
)

type Backend struct {
	Store *profile.Store
}

func NewBackend() *Backend {
	return &Backend{
		Store: profile.NewStore(),
	}
}

func (b *Backend) HandleWebSocket(w http.ResponseWriter, r *http.Request) {
	dispatch := func(svc string, body []byte) map[string]any {
		return routes.DispatchPsyNetRPC(b.Store, svc, body)
	}
	responses.HandlePsyNetWebSocket(b.Store, dispatch, w, r)
}

func (b *Backend) RouteHTTP(w http.ResponseWriter, r *http.Request) (catalogKey, category string, handled bool) {
	return routes.RouteHTTP(b.Store, w, r)
}

func (b *Backend) DispatchRPC(service string, reqBody []byte) map[string]any {
	return routes.DispatchPsyNetRPC(b.Store, service, reqBody)
}
