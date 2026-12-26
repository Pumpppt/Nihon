// Package state keeps one account per Steam player. Nothing is tied to a fixed
// SteamID or username: accounts are created dynamically from the game's Steam auth ticket.
package state

import (
	"net/http"
	"strings"
	"sync"
	"sync/atomic"
)

type State struct {
	mu               sync.Mutex
	activeSteamID    string
	fallbackUsername string
	unlockAll        bool
	baseInvCache     []byte
	accounts         map[string]*Account
	nextSteamOrderID atomic.Int64
}

func NewState() *State {
	s := &State{
		unlockAll:    true,
		baseInvCache: defaultInventoryCache(),
		accounts:     map[string]*Account{},
	}
	s.nextSteamOrderID.Store(1000)
	return s
}

func (s *State) SetUnlockAll(enabled bool) {
	s.mu.Lock()
	s.unlockAll = enabled
	s.mu.Unlock()
}

func (s *State) UnlockAll() bool {
	s.mu.Lock()
	defer s.mu.Unlock()
	return s.unlockAll
}

func (s *State) BaseInventoryCache() []byte {
	return s.baseInvCache
}

func (s *State) NextSteamOrderID() int64 {
	return s.nextSteamOrderID.Add(1)
}

func (s *State) SetActiveUsername(name string) {
	name = strings.TrimSpace(name)
	if name == "" {
		return
	}
	s.mu.Lock()
	s.fallbackUsername = name
	if s.activeSteamID != "" {
		if a := s.accounts[s.activeSteamID]; a != nil && a.Username == "" {
			a.Username = name
		}
	}
	s.mu.Unlock()
}

// Observe resolves the calling player from the request's Steam auth session ticket,
// creating or updating their account dynamically with zero hardcoded identity.
func (s *State) Observe(r *http.Request) string {
	id := ParseRequestIdentity(r)

	s.mu.Lock()
	defer s.mu.Unlock()

	key := id.SteamID
	if key == "" {
		key = s.activeSteamID
	}
	if key == "" {
		key = "pending"
	}

	a := s.accounts[key]
	if a == nil {
		name := id.Username
		if name == "" {
			name = s.fallbackUsername
		}
		a = newAccount(id.SteamID, name)
		s.accounts[key] = a
	} else {
		if id.SteamID != "" {
			a.SteamID = id.SteamID
		}
		if id.Username != "" {
			a.Username = id.Username
		}
	}

	if id.SteamID != "" {
		s.activeSteamID = id.SteamID
	}
	return key
}

func (s *State) WithAccount(key string, fn func(*Account)) {
	s.mu.Lock()
	defer s.mu.Unlock()
	a := s.accounts[key]
	if a == nil {
		a = newAccount(key, s.fallbackUsername)
		s.accounts[key] = a
	}
	fn(a)
}

func (s *State) ActiveUsername() string {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.activeSteamID != "" {
		if a := s.accounts[s.activeSteamID]; a != nil && a.Username != "" {
			return a.Username
		}
	}
	return s.fallbackUsername
}
