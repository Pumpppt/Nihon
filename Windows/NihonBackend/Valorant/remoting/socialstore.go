package remoting

import (
	"encoding/json"
	"nihon/backend/Valorant/state"
	"strings"
	"sync"
)

type SocialStore struct {
	mu       sync.Mutex
	loaded   bool
	accounts map[string]*SocialAccountStore
}

func (st *SocialStore) ensureLoadedLocked() {
	if st.loaded {
		return
	}
	st.loaded = true
	raw, err := state.ReadData("valorant-social.json", "valorant\x5fsocial.json")
	if err != nil {
		return
	}
	var disk map[string]*SocialAccountStore
	if json.Unmarshal(raw, &disk) == nil && disk != nil {
		migrated := false
		cleaned := make(map[string]*SocialAccountStore, len(disk))
		for k, acc := range disk {
			if acc == nil {
				continue
			}
			newKey := k
			if strings.HasPrefix(k, "puuid:") {
				rawID := strings.TrimPrefix(k, "puuid:")
				cleanID := state.SanitizeID(rawID)
				if cleanID != "" && cleanID != rawID {
					newKey = "puuid:" + cleanID
					migrated = true
				}
			}
			for i := range acc.Friends {
				cleanID := state.SanitizeID(stripPID(acc.Friends[i].PUUID))
				if cleanID != "" && cleanID != acc.Friends[i].PUUID {
					acc.Friends[i].PUUID = cleanID
					acc.Friends[i].PID = cleanID + "@" + chatDomain
					migrated = true
				}
			}
			for i := range acc.FriendRequests {
				cleanID := state.SanitizeID(stripPID(acc.FriendRequests[i].PUUID))
				if cleanID != "" && cleanID != acc.FriendRequests[i].PUUID {
					acc.FriendRequests[i].PUUID = cleanID
					acc.FriendRequests[i].PID = cleanID + "@" + chatDomain
					migrated = true
				}
			}
			cleaned[newKey] = acc
		}
		st.accounts = cleaned
		if migrated {
			st.saveLocked()
		}
	}
}

func (st *SocialStore) saveLocked() { state.WriteData("valorant-social.json", st.accounts) }

func normalizeRiotKey(gameName, gameTag string) string {
	gn := strings.ToLower(strings.TrimSpace(gameName))
	gt := strings.ToLower(strings.TrimSpace(strings.TrimPrefix(gameTag, "#")))
	if gn == "" {
		return ""
	}
	if gt == "" {
		return gn
	}
	return gn + "#" + gt
}

func stripPID(v string) string { return state.StripPID(v) }

// accountBucketKey is the PUUID, so renaming keeps the friend list.
func accountBucketKey(puuid string) string { return "puuid:" + stripPID(puuid) }

func (st *SocialStore) accountLocked(key string) *SocialAccountStore {
	st.ensureLoadedLocked()
	k := strings.ToLower(strings.TrimSpace(key))
	acc, ok := st.accounts[k]
	if !ok || acc == nil {
		acc = &SocialAccountStore{
			Friends:          []FriendEntry{},
			FriendRequests:   []FriendRequestEntry{},
			Blocked:          []FriendEntry{},
			OfflineOverrides: map[string]bool{},
		}
		st.accounts[k] = acc
	}
	if acc.OfflineOverrides == nil {
		acc.OfflineOverrides = map[string]bool{}
	}
	return acc
}
