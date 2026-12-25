package remoting

import (
	"net/http"
	"nihon/backend/Valorant/routes"
	"strings"
)

func (srv *Server) handleFriendRequestPost(r *http.Request, puuid, gn, tl string) {
	body := routes.Body(r)
	str := func(keys ...string) string { return routes.Str(body, keys...) }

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
