package fortnite

import (
	"net/http"

	"nihon/backend/Fortnite/routes"
)

type Backend struct{}

func NewBackend() *Backend {
	return &Backend{}
}

func (b *Backend) RouteHTTP(w http.ResponseWriter, r *http.Request) (catalogKey, category string, handled bool) {
	return routes.RouteHTTP(w, r)
}
