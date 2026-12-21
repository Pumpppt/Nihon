package valorant

type Backend struct {
	State *State
}

func NewBackend() *Backend {
	return &Backend{
		State: NewState(),
	}
}
