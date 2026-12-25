// Package state keeps one account per player. Nothing is tied to a fixed
// PUUID or name: accounts are created from whatever the client presents.
package state

import (
	"encoding/json"
	"strings"
	"sync"
)

type State struct {
	mu        sync.Mutex
	active    string
	machineID string
	profiles  map[string]*Account
}

func NewState() *State {
	s := &State{profiles: map[string]*Account{}}
	s.load()
	if s.machineID == "" {
		s.machineID = NewID()
	}
	if s.active == "" {
		s.active = NewID()
	}
	s.Update(s.active, func(*Account) {})
	return s
}

func (s *State) MachineID() string { return s.machineID }

// Active is the player used when a request names nobody.
func (s *State) Active() string {
	s.mu.Lock()
	defer s.mu.Unlock()
	return s.active
}

func (s *State) accountLocked(puuid string) (*Account, bool) {
	if a := s.profiles[puuid]; a != nil {
		return a, false
	}
	a := &Account{PUUID: puuid}
	a.fill()
	s.profiles[puuid] = a
	return a, true
}

func clone(a *Account) Account {
	var out Account
	raw, _ := json.Marshal(a)
	_ = json.Unmarshal(raw, &out)
	out.fill()
	return out
}

// Get returns a copy of an account, creating it if the client is new.
func (s *State) Get(puuid string) Account {
	s.mu.Lock()
	defer s.mu.Unlock()
	if puuid == "" {
		puuid = s.active
	}
	a, created := s.accountLocked(puuid)
	if created {
		s.saveLocked()
	}
	return clone(a)
}

// Update changes an account and saves.
func (s *State) Update(puuid string, change func(*Account)) Account {
	s.mu.Lock()
	defer s.mu.Unlock()
	if puuid == "" {
		puuid = s.active
	}
	a, _ := s.accountLocked(puuid)
	change(a)
	s.saveLocked()
	return clone(a)
}

// SetProfile is the login entry point for a launcher. Empty values are kept.
func (s *State) SetProfile(gameName, tagLine, puuid string) {
	s.mu.Lock()
	if id := SanitizeID(puuid); id != "" {
		s.active = id
	}
	id := s.active
	s.mu.Unlock()
	s.Rename(id, gameName, tagLine)
}

func (s *State) Rename(puuid, gameName, tagLine string) Account {
	return s.Update(puuid, func(a *Account) {
		if v := strings.TrimSpace(gameName); v != "" {
			a.GameName = v
		}
		if v := strings.TrimSpace(strings.TrimPrefix(tagLine, "#")); v != "" {
			a.TagLine = v
		}
	})
}

// Find looks a player up by PUUID, Riot ID, or a shortened PUUID sent as name.
func (s *State) Find(targetID, gameName, tagLine string) (Account, bool) {
	s.mu.Lock()
	defer s.mu.Unlock()
	wantID := StripPID(targetID)
	name, tag := strings.TrimSpace(gameName), strings.TrimSpace(strings.TrimPrefix(tagLine, "#"))
	for id, a := range s.profiles {
		short := (tag == "" || tag == "????") && len(name) >= 8 && strings.HasPrefix(StripPID(id), strings.ToLower(name))
		if (wantID != "" && StripPID(id) == wantID) ||
			(name != "" && strings.EqualFold(a.GameName, name) && strings.EqualFold(a.TagLine, tag)) || short {
			return clone(a), true
		}
	}
	return Account{}, false
}
