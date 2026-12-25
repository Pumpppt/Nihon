package remoting

import (
	"strings"

	"nihon/backend/Valorant/state"
)

// migrateSocial moves friend lists saved under a Riot ID to the player's PUUID.
func migrateSocial(s *state.State, st *SocialStore) {
	st.mu.Lock()
	defer st.mu.Unlock()
	st.ensureLoadedLocked()
	for key, account := range st.accounts {
		riotID, ok := strings.CutPrefix(key, "riot:")
		if !ok {
			continue
		}
		name, tag, _ := strings.Cut(riotID, "#")
		if a, found := s.Find("", name, tag); found && st.accounts[accountBucketKey(a.PUUID)] == nil {
			st.accounts[accountBucketKey(a.PUUID)] = account
			delete(st.accounts, key)
		}
	}
}
