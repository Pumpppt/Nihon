package remoting

import (
	"fmt"
	"time"
)

// matchChanged opens pregame/coregame MUC rooms and notifies clients via RMS.
func (srv *Server) matchChanged(matchID, matchState, region string, players []string) {
	if region == "" {
		region = "eu"
	}
	reg := region + "1"
	domain := reg + ".pvp.net"

	for _, puuid := range players {
		if puuid == "" {
			continue
		}
		switch matchState {
		case "pregame":
			cid := matchID + "@ares-pregame." + domain
			srv.openConversation(puuid, newConversation(cid, "groupchat", "", "", "", reg))
			srv.sendParticipants(puuid, cid)
		case "coregame":
			allCID := matchID + "@ares-coregame." + domain
			teamCID := matchID + "-blue@ares-coregame." + domain
			srv.openConversation(puuid, newConversation(allCID, "groupchat", "", "", "", reg))
			srv.sendParticipants(puuid, allCID)
			srv.openConversation(puuid, newConversation(teamCID, "groupchat", "", "", "", reg))
			srv.sendParticipants(puuid, teamCID)
		}

		var resources []string
		service := "coregame"
		if matchState == "pregame" {
			service = "pregame"
			resources = []string{
				"ares-pregame/pregame/v1/players/" + puuid,
				"ares-pregame/pregame/v1/matches/" + matchID,
			}
		} else {
			resources = []string{
				"ares-coregame/core-game/v1/players/" + puuid,
				"ares-coregame/core-game/v1/matches/" + matchID,
			}
		}
		now := time.Now()
		for _, res := range resources {
			srv.sendTo(puuid, "OnJsonApiEvent_riot-messaging-service_v1_message", "/riot-messaging-service/v1/message/"+res, "Create", map[string]any{
				"ackRequired": false,
				"id":          fmt.Sprintf("match-%d", now.UnixNano()),
				"payload":     "",
				"resource":    res,
				"service":     service,
				"timestamp":   now.UnixMilli(),
				"version":     "1",
			})
		}
	}
}
