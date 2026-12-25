package remoting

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
		id := srv.profile(srv.owner(c))
		friends := srv.buildFriendsPayload(id.puuid, id.gn, id.tl)
		reqs := srv.buildFriendRequestsPayload(id.puuid, id.gn, id.tl)
		pres := srv.buildPresencesPayload(id.puuid, id.gn, id.tl, id.partyID, id.ver, id.lvl)
		for _, v := range []string{"v3", "v4"} {
			c.pushList("OnJsonApiEvent_chat_"+v+"_friends", "/chat/"+v+"/friends", "friends", "puuid", friends)
		}
		c.pushList("OnJsonApiEvent_chat_v4_friendrequests", "/chat/v4/friendrequests", "requests", "id", reqs)
		c.pushList("OnJsonApiEvent_chat_v4_presences", "/chat/v4/presences", "presences", "puuid", pres)
	}
}
