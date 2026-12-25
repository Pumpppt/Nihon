package remoting

import (
	"strings"
)

func (st *SocialStore) AcceptFriendRequest(myPUUID, myName, myTag, targetID string) bool {
	st.mu.Lock()
	defer st.mu.Unlock()

	myKey := accountBucketKey(myPUUID)
	myAcc := st.accountLocked(myKey)

	idx := st.matchRequestLocked(myAcc.FriendRequests, targetID)
	if idx == -1 || myAcc.FriendRequests[idx].Direction != "incoming" {
		return false
	}
	matched := myAcc.FriendRequests[idx]
	myAcc.FriendRequests = append(myAcc.FriendRequests[:idx], myAcc.FriendRequests[idx+1:]...)

	myAcc.Friends = upsertFriend(myAcc.Friends, FriendEntry{
		PUUID:    matched.PUUID,
		GameName: matched.GameName,
		GameTag:  matched.GameTag,
		Name:     matched.Name,
		PID:      matched.PID,
		Region:   chatRegion,
	})

	otherKey := accountBucketKey(matched.PUUID)
	if otherKey != "" && otherKey != myKey {
		otherAcc := st.accountLocked(otherKey)
		filteredOther := make([]FriendRequestEntry, 0, len(otherAcc.FriendRequests))
		for _, r := range otherAcc.FriendRequests {
			if stripPID(r.PUUID) == stripPID(myPUUID) || strings.EqualFold(normalizeRiotKey(r.GameName, r.GameTag), normalizeRiotKey(myName, myTag)) {
				continue
			}
			filteredOther = append(filteredOther, r)
		}
		otherAcc.FriendRequests = filteredOther
		otherAcc.Friends = upsertFriend(otherAcc.Friends, FriendEntry{
			PUUID:    stripPID(myPUUID),
			GameName: myName,
			GameTag:  myTag,
			Name:     myName,
			PID:      stripPID(myPUUID) + "@" + chatDomain,
			Region:   chatRegion,
		})
	}
	st.saveLocked()
	return true
}

func (st *SocialStore) RemoveRequestOrFriend(myPUUID, myName, myTag, targetID string, removeFriend bool) {
	st.mu.Lock()
	defer st.mu.Unlock()

	myKey := accountBucketKey(myPUUID)
	myAcc := st.accountLocked(myKey)

	if idx := st.matchRequestLocked(myAcc.FriendRequests, targetID); idx != -1 {
		matched := myAcc.FriendRequests[idx]
		myAcc.FriendRequests = append(myAcc.FriendRequests[:idx], myAcc.FriendRequests[idx+1:]...)
		otherKey := accountBucketKey(matched.PUUID)
		if otherKey != "" && otherKey != myKey {
			otherAcc := st.accountLocked(otherKey)
			filteredOther := make([]FriendRequestEntry, 0, len(otherAcc.FriendRequests))
			for _, r := range otherAcc.FriendRequests {
				if stripPID(r.PUUID) == stripPID(myPUUID) || strings.EqualFold(normalizeRiotKey(r.GameName, r.GameTag), normalizeRiotKey(myName, myTag)) {
					continue
				}
				filteredOther = append(filteredOther, r)
			}
			otherAcc.FriendRequests = filteredOther
		}
	}

	if removeFriend {
		t := stripPID(targetID)
		filteredFriends := make([]FriendEntry, 0, len(myAcc.Friends))
		for _, f := range myAcc.Friends {
			if stripPID(f.PUUID) == t || stripPID(f.PID) == t {
				continue
			}
			filteredFriends = append(filteredFriends, f)
		}
		myAcc.Friends = filteredFriends
	}
	st.saveLocked()
}
