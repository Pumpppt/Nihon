package remoting

import (
	"net/http"
	"regexp"
	"strings"

	"nihon/backend/Valorant/routes"
)

var (
	friendsPath  = regexp.MustCompile(`^/(chat/v[1-6]|friends/v1)/friends$`)
	oneFriend    = regexp.MustCompile(`^/(?:chat/v[1-6]|friends/v1)/friends/(.+)$`)
	requestsPath = regexp.MustCompile(`^/(chat/v[1-5]/friendrequests|friends/v1/requests)$`)
)

func handleSocial(c *call) (int, bool, bool) {
	srv, r, me := c.srv, c.r, c.id.puuid
	done := func(status int, handled bool) (int, bool, bool) { return status, handled, true }
	if m := oneFriend.FindStringSubmatch(c.p); m != nil && r.Method == http.MethodDelete {
		srv.removeFriend(me, strings.Trim(m[1], "/"))
		return done(c.noContent())
	}
	switch {
	case friendsPath.MatchString(c.p):
		if r.Method == http.MethodDelete {
			target := routes.Str(routes.Body(r), "pid", "puuid", "id")
			if target == "" {
				target = r.URL.Query().Get("puuid")
			}
			srv.removeFriend(me, target)
		}
		return done(c.send(srv.buildFriendsPayload(me, c.id.gn, c.id.tl)))

	case requestsPath.MatchString(c.p):
		switch r.Method {
		case http.MethodPost, http.MethodPut:
			srv.handleFriendRequestPost(r, me, c.id.gn, c.id.tl)
		case http.MethodDelete:
			target := r.URL.Query().Get("puuid")
			if target == "" {
				target = r.URL.Query().Get("id")
			}
			if target == "" {
				target = routes.Str(routes.Body(r), "puuid", "pid", "id")
			}
			if target != "" {
				sharedSocialStore.RemoveRequestOrFriend(me, c.id.gn, c.id.tl, target, false)
				srv.pushSocialWAMPUpdates()
			}
			return done(c.noContent())
		}
		return done(c.send(srv.buildFriendRequestsPayload(me, c.id.gn, c.id.tl)))

	case c.p == "/chat/v3/presences" || c.p == "/chat/v4/presences":
		return done(c.send(srv.buildPresencesPayload(me, c.id.gn, c.id.tl, c.id.partyID, c.id.ver, c.id.lvl)))
	}
	return 0, false, false
}
