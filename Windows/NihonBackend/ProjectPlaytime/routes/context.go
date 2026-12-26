package routes

import (
	"net/http"

	"nihon/backend/ProjectPlaytime/responses"
	"nihon/backend/ProjectPlaytime/state"
)

type request struct {
	s   *state.State
	w   http.ResponseWriter
	r   *http.Request
	p   string
	key string
}

func (q *request) send(payload any) {
	responses.JSON(q.w, http.StatusOK, payload)
}

func (q *request) sendRaw(raw []byte) {
	responses.RawJSON(q.w, http.StatusOK, raw)
}
