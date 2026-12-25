package remoting

import (
	"fmt"
	"time"
)

func (st *SocialStore) SendFriendRequest(fromPUUID, fromName, fromTag, toPUUID, toName, toTag string) (string, bool) {
	st.mu.Lock()
	defer st.mu.Unlock()

	fromKey := accountBucketKey(fromPUUID)
	toKey := accountBucketKey(toPUUID)
	if fromKey == "" || toKey == "" || fromKey == toKey {
		return "", false
	}

	fromAcc := st.accountLocked(fromKey)
	toAcc := st.accountLocked(toKey)

	resolvedPUUID := stripPID(toPUUID)
	fromID := stripPID(fromPUUID)
	if fromID == "" {
		fromID = fromKey
	}

	now := time.Now().UTC().Format(time.RFC3339)
	reqID := fmt.Sprintf("req-%s-%s", fromKey, toKey)

	outReq := FriendRequestEntry{
		ID:           reqID,
		PUUID:        resolvedPUUID,
		GameName:     toName,
		GameTag:      toTag,
		Name:         toName,
		PID:          resolvedPUUID + "@" + chatDomain,
		Region:       chatRegion,
		Direction:    "outgoing",
		Subscription: "pending_out",
		Timestamp:    now,
	}
	fromAcc.FriendRequests = upsertRequest(fromAcc.FriendRequests, outReq)

	inReq := FriendRequestEntry{
		ID:           reqID,
		PUUID:        fromID,
		GameName:     fromName,
		GameTag:      fromTag,
		Name:         fromName,
		PID:          fromID + "@" + chatDomain,
		Region:       chatRegion,
		Direction:    "incoming",
		Subscription: "pending_in",
		Timestamp:    now,
	}
	toAcc.FriendRequests = upsertRequest(toAcc.FriendRequests, inReq)

	st.saveLocked()
	return toKey, true
}
