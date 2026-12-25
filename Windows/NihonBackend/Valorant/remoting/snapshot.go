package remoting

import (
	"strings"
)

func (st *SocialStore) matchRequestLocked(list []FriendRequestEntry, target string) int {
	t := stripPID(target)
	if t == "" {
		return -1
	}
	for i, r := range list {
		if stripPID(r.PUUID) == t || stripPID(r.PID) == t || strings.EqualFold(r.ID, target) {
			return i
		}
		if rk := normalizeRiotKey(r.GameName, r.GameTag); rk != "" && rk == t {
			return i
		}
	}
	return -1
}

func (st *SocialStore) Snapshot(puuid, gameName, gameTag string) (friends []FriendEntry, requests []FriendRequestEntry, blocked []FriendEntry, offline map[string]bool) {
	st.mu.Lock()
	defer st.mu.Unlock()
	key := accountBucketKey(puuid)
	acc := st.accountLocked(key)
	friends = append([]FriendEntry(nil), acc.Friends...)
	requests = append([]FriendRequestEntry(nil), acc.FriendRequests...)
	blocked = append([]FriendEntry(nil), acc.Blocked...)
	offline = make(map[string]bool, len(acc.OfflineOverrides))
	for k, v := range acc.OfflineOverrides {
		offline[k] = v
	}
	return friends, requests, blocked, offline
}

func (st *SocialStore) SetOfflineOverride(myPUUID, myName, myTag string, offline bool) {
	st.mu.Lock()
	defer st.mu.Unlock()
	key := accountBucketKey(myPUUID)
	acc := st.accountLocked(key)
	acc.OfflineOverrides[key] = offline
	st.saveLocked()
}

func upsertRequest(list []FriendRequestEntry, entry FriendRequestEntry) []FriendRequestEntry {
	for i, r := range list {
		if strings.EqualFold(r.ID, entry.ID) || (stripPID(r.PUUID) == stripPID(entry.PUUID) && r.Direction == entry.Direction) {
			list[i] = entry
			return list
		}
	}
	return append(list, entry)
}

func upsertFriend(list []FriendEntry, entry FriendEntry) []FriendEntry {
	for i, f := range list {
		if stripPID(f.PUUID) == stripPID(entry.PUUID) || (entry.GameName != "" && strings.EqualFold(normalizeRiotKey(f.GameName, f.GameTag), normalizeRiotKey(entry.GameName, entry.GameTag))) {
			list[i] = entry
			return list
		}
	}
	return append(list, entry)
}
