package remoting

import (
	"nihon/backend/Valorant/state"
	"encoding/json"
	"fmt"
	"net/http"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"time"
)

type FriendEntry struct {
	PUUID    string `json:"puuid"`
	GameName string `json:"game_name"`
	GameTag  string `json:"game_tag"`
	Name     string `json:"name"`
	PID      string `json:"pid"`
	Region   string `json:"region"`
	Note     string `json:"note"`
}

type FriendRequestEntry struct {
	ID           string `json:"id"`
	PUUID        string `json:"puuid"`
	GameName     string `json:"game_name"`
	GameTag      string `json:"game_tag"`
	Name         string `json:"name"`
	PID          string `json:"pid"`
	Region       string `json:"region"`
	Direction    string `json:"direction"` // "incoming" | "outgoing"
	Subscription string `json:"subscription"`
	Timestamp    string `json:"timestamp"`
}

type SocialAccountStore struct {
	Friends          []FriendEntry        `json:"friends"`
	FriendRequests   []FriendRequestEntry `json:"friendRequests"`
	Blocked          []FriendEntry        `json:"blocked"`
	OfflineOverrides map[string]bool      `json:"offlineOverrides,omitempty"`
}

type SocialStore struct {
	mu       sync.Mutex
	loaded   bool
	accounts map[string]*SocialAccountStore
}

var sharedSocialStore = &SocialStore{
	accounts: map[string]*SocialAccountStore{},
}

func socialFilePath() string {
	base := os.Getenv("LOCALAPPDATA")
	if base == "" {
		base = os.TempDir()
	}
	return filepath.Join(base, "Nihon", "valorant_social.json")
}

func (st *SocialStore) ensureLoadedLocked() {
	if st.loaded {
		return
	}
	st.loaded = true
	raw, err := os.ReadFile(socialFilePath())
	if err != nil {
		return
	}
	var disk map[string]*SocialAccountStore
	if json.Unmarshal(raw, &disk) == nil && disk != nil {
		st.accounts = disk
	}
}

func (st *SocialStore) saveLocked() {
	raw, err := json.MarshalIndent(st.accounts, "", "  ")
	if err != nil {
		return
	}
	p := socialFilePath()
	_ = os.MkdirAll(filepath.Dir(p), 0o755)
	_ = os.WriteFile(p, raw, 0o644)
}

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

func stripPID(val string) string {
	v := strings.ToLower(strings.TrimSpace(val))
	if at := strings.IndexByte(v, '@'); at != -1 {
		v = v[:at]
	}
	return v
}

func accountBucketKey(puuid, gameName, gameTag string) string {
	if rk := normalizeRiotKey(gameName, gameTag); rk != "" {
		return "riot:" + rk
	}
	return "puuid:" + stripPID(puuid)
}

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

func (st *SocialStore) findTargetPUUIDLocked(gameName, gameTag, fallbackPUUID string) string {
	targetRiot := normalizeRiotKey(gameName, gameTag)
	base := os.Getenv("LOCALAPPDATA")
	if base == "" {
		base = os.TempDir()
	}
	if targetRiot != "" {
		if raw, err := os.ReadFile(filepath.Join(base, "Nihon", "valorant_state.json")); err == nil {
			var ps struct {
				PUUID    string `json:"puuid"`
				GameName string `json:"gameName"`
				TagLine  string `json:"tagLine"`
				Profiles map[string]struct {
					PUUID    string `json:"puuid"`
					GameName string `json:"gameName"`
					TagLine  string `json:"tagLine"`
				} `json:"profiles"`
			}
			if json.Unmarshal(raw, &ps) == nil {
				for pid, prof := range ps.Profiles {
					if normalizeRiotKey(prof.GameName, prof.TagLine) == targetRiot {
						if prof.PUUID != "" {
							return stripPID(prof.PUUID)
						}
						return stripPID(pid)
					}
				}
				if normalizeRiotKey(ps.GameName, ps.TagLine) == targetRiot && ps.PUUID != "" {
					return stripPID(ps.PUUID)
				}
			}
		}
	}
	if p := stripPID(fallbackPUUID); p != "" {
		return p
	}
	if targetRiot != "" {
		return targetRiot
	}
	return ""
}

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
	key := accountBucketKey(puuid, gameName, gameTag)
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

func (st *SocialStore) SendFriendRequest(fromPUUID, fromName, fromTag, toPUUID, toName, toTag string) (string, bool) {
	st.mu.Lock()
	defer st.mu.Unlock()

	fromKey := accountBucketKey(fromPUUID, fromName, fromTag)
	toKey := accountBucketKey(toPUUID, toName, toTag)
	if fromKey == "" || toKey == "" || fromKey == toKey {
		return "", false
	}

	fromAcc := st.accountLocked(fromKey)
	toAcc := st.accountLocked(toKey)

	resolvedPUUID := st.findTargetPUUIDLocked(toName, toTag, toPUUID)
	if resolvedPUUID == "" {
		resolvedPUUID = toKey
	}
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
		PID:          resolvedPUUID + "@eu1.pvp.net",
		Region:       "eu1",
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
		PID:          fromID + "@eu1.pvp.net",
		Region:       "eu1",
		Direction:    "incoming",
		Subscription: "pending_in",
		Timestamp:    now,
	}
	toAcc.FriendRequests = upsertRequest(toAcc.FriendRequests, inReq)

	st.saveLocked()
	return toKey, true
}

func (st *SocialStore) AcceptFriendRequest(myPUUID, myName, myTag, targetID string) bool {
	st.mu.Lock()
	defer st.mu.Unlock()

	myKey := accountBucketKey(myPUUID, myName, myTag)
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
		Region:   "eu1",
	})

	otherKey := accountBucketKey(matched.PUUID, matched.GameName, matched.GameTag)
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
			PID:      stripPID(myPUUID) + "@eu1.pvp.net",
			Region:   "eu1",
		})
	}
	st.saveLocked()
	return true
}

func (st *SocialStore) RemoveRequestOrFriend(myPUUID, myName, myTag, targetID string, removeFriend bool) {
	st.mu.Lock()
	defer st.mu.Unlock()

	myKey := accountBucketKey(myPUUID, myName, myTag)
	myAcc := st.accountLocked(myKey)

	if idx := st.matchRequestLocked(myAcc.FriendRequests, targetID); idx != -1 {
		matched := myAcc.FriendRequests[idx]
		myAcc.FriendRequests = append(myAcc.FriendRequests[:idx], myAcc.FriendRequests[idx+1:]...)
		otherKey := accountBucketKey(matched.PUUID, matched.GameName, matched.GameTag)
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

func (st *SocialStore) SetOfflineOverride(myPUUID, myName, myTag string, offline bool) {
	st.mu.Lock()
	defer st.mu.Unlock()
	key := accountBucketKey(myPUUID, myName, myTag)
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

func (srv *Server) buildFriendsPayload(puuid, gn, tl string) map[string]any {
	friends, _, _, _ := sharedSocialStore.Snapshot(puuid, gn, tl)
	out := make([]map[string]any, 0, len(friends))
	for _, f := range friends {
		pid := f.PID
		if pid == "" {
			pid = f.PUUID + "@eu1.pvp.net"
		}
		out = append(out, map[string]any{
			"puuid":        f.PUUID,
			"game_name":    f.GameName,
			"game_tag":     f.GameTag,
			"name":         f.Name,
			"pid":          pid,
			"region":       f.Region,
			"note":         f.Note,
			"subscription": "both",
		})
	}
	return map[string]any{"friends": out}
}

func (srv *Server) buildFriendRequestsPayload(puuid, gn, tl string) map[string]any {
	_, reqs, _, _ := sharedSocialStore.Snapshot(puuid, gn, tl)
	out := make([]map[string]any, 0, len(reqs))
	for _, r := range reqs {
		pid := r.PID
		if pid == "" {
			pid = r.PUUID + "@eu1.pvp.net"
		}
		out = append(out, map[string]any{
			"id":           r.ID,
			"puuid":        r.PUUID,
			"game_name":    r.GameName,
			"game_tag":     r.GameTag,
			"name":         r.Name,
			"pid":          pid,
			"region":       r.Region,
			"direction":    r.Direction,
			"subscription": r.Subscription,
			"timestamp":    r.Timestamp,
		})
	}
	return map[string]any{"requests": out}
}

func (srv *Server) buildPresencesPayload(puuid, gn, tl, partyID, ver string, lvl int) map[string]any {
	friends, _, _, offlineMap := sharedSocialStore.Snapshot(puuid, gn, tl)
	myKey := accountBucketKey(puuid, gn, tl)
	local := srv.buildLocalPresence(puuid, gn, tl, partyID, ver, lvl)
	if offlineMap[myKey] {
		local["state"] = "offline"
	}
	list := []map[string]any{local}
	for _, f := range friends {
		pid := f.PID
		if pid == "" {
			pid = f.PUUID + "@eu1.pvp.net"
		}
		entry := map[string]any{
			"actor": nil, "basic": "", "details": nil,
			"game_name": f.GameName, "game_tag": f.GameTag, "location": nil, "msg": "",
			"name": f.Name, "patchline": "live", "pid": pid,
			"platform": "riot", "private": "", "privateJwt": nil,
			"product": "valorant", "puuid": f.PUUID, "region": "eu1",
			"resource": "RC-NIHON", "state": "offline", "summary": "",
			"time": time.Now().UTC().UnixMilli(),
		}
		if srv.isOnline(f.PUUID) {
			other := srv.buildLocalPresence(f.PUUID, f.GameName, f.GameTag, srv.profile(f.PUUID).partyID, ver, lvl)
			entry["state"], entry["private"] = other["state"], other["private"]
		}
		list = append(list, entry)
	}
	// party members need a presence too, friends or not
	for _, id := range state.PartyMembers(partyID) {
		listed := false
		for _, e := range list {
			listed = listed || e["puuid"] == id
		}
		if !listed {
			p := srv.profile(id)
			list = append(list, srv.buildLocalPresence(p.puuid, p.gn, p.tl, partyID, ver, lvl))
		}
	}
	return map[string]any{"presences": list}
}

// pushSocialWAMPUpdates sends every connected window its own friends, requests
// and presences. Entries that disappeared get an explicit "Delete" event.
func (srv *Server) pushSocialWAMPUpdates() {
	srv.socialPushMu.Lock()
	defer srv.socialPushMu.Unlock()

	srv.wampMu.RLock()
	clients := make([]*wampClient, 0, len(srv.wampClients))
	for c := range srv.wampClients {
		clients = append(clients, c)
	}
	srv.wampMu.RUnlock()

	for _, c := range clients {
		id := srv.profile(c.puuid)
		friends := srv.buildFriendsPayload(id.puuid, id.gn, id.tl)
		reqs := srv.buildFriendRequestsPayload(id.puuid, id.gn, id.tl)
		pres := srv.buildPresencesPayload(id.puuid, id.gn, id.tl, id.partyID, id.ver, id.lvl)
		for _, v := range []string{"v3", "v4"} {
			c.pushList("OnJsonApiEvent_chat_"+v+"_friends", "/chat/"+v+"/friends", "friends", "puuid", friends)
		}
		c.pushList("OnJsonApiEvent_chat_v4_friendrequests", "/chat/v4/friendrequests", "requests", "id", reqs)
		c.emit("OnJsonApiEvent_chat_v4_presences", "/chat/v4/presences", "Update", pres)
	}
}

func (c *wampClient) subscribed(topic string) bool {
	c.mu.Lock()
	defer c.mu.Unlock()
	return c.subs[topic]
}

func (c *wampClient) emit(topic, uri, eventType string, data any) {
	if c.subscribed(topic) {
		_ = c.sendJSON([]any{8, topic, map[string]any{"data": data, "eventType": eventType, "uri": uri}})
	}
}

func (c *wampClient) pushList(topic, uri, field, key string, payload map[string]any) {
	items, _ := payload[field].([]map[string]any)
	now := map[string]map[string]any{}
	for _, it := range items {
		k, _ := it[key].(string)
		now[k] = it
	}
	for k, old := range c.sent[topic] {
		if _, ok := now[k]; !ok {
			c.emit(topic, uri, "Delete", map[string]any{field: []map[string]any{old}})
		}
	}
	c.sent[topic] = now
	c.emit(topic, uri, "Update", payload)
}

func (srv *Server) handleFriendRequestPost(r *http.Request, puuid, gn, tl string) {
	var body map[string]any
	_ = json.NewDecoder(r.Body).Decode(&body)
	str := func(keys ...string) string {
		for _, k := range keys {
			if v, _ := body[k].(string); v != "" {
				return v
			}
		}
		return ""
	}

	action := strings.ToLower(str("action"))
	targetID := str("puuid", "id", "pid")
	gameName := str("game_name", "gameName")
	gameTag := str("game_tag", "tagLine", "tag_line")
	if riotID := str("riot_id"); gameName == "" && strings.Contains(riotID, "#") {
		parts := strings.SplitN(riotID, "#", 2)
		gameName, gameTag = parts[0], parts[1]
	}
	target, known := srv.findProfile(targetID, gameName, gameTag)

	switch action {
	case "decline", "cancel", "reject":
		sharedSocialStore.RemoveRequestOrFriend(puuid, gn, tl, targetID, false)
	default:
		// A POST naming someone who already sent us a request is an accept.
		accepted := targetID != "" && sharedSocialStore.AcceptFriendRequest(puuid, gn, tl, targetID)
		if !accepted && known {
			accepted = sharedSocialStore.AcceptFriendRequest(puuid, gn, tl, target.puuid)
		}
		// Unknown names are ignored rather than saved as ghost accounts.
		if !accepted && known && target.puuid != puuid {
			sharedSocialStore.SendFriendRequest(puuid, gn, tl, target.puuid, target.gn, target.tl)
		}
	}
	srv.pushSocialWAMPUpdates()
}
