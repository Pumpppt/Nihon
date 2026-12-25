package remoting

import (
	"fmt"
	"strconv"
	"time"

	"nihon/backend/Valorant/state"
)

// partyChanged tells the affected windows to reload their party.
func (srv *Server) partyChanged(partyIDs, puuids []string) {
	type resVer struct {
		res string
		ver string
	}
	seen := map[string]bool{}
	for _, puuid := range puuids {
		if seen[puuid] {
			continue
		}
		seen[puuid] = true
		resources := []resVer{{res: "players/" + puuid, ver: strconv.Itoa(state.PlayerVersion(puuid))}}
		for _, id := range partyIDs {
			if id != "" {
				resources = append(resources, resVer{res: "parties/" + id, ver: strconv.Itoa(state.PartyVersion(id))})
			}
		}
		for _, item := range resources {
			resource := "ares-parties/parties/v1/" + item.res
			now := time.Now()
			srv.sendTo(puuid, "OnJsonApiEvent_riot-messaging-service_v1_message", "/riot-messaging-service/v1/message/"+resource, "Create", map[string]any{
				"ackRequired": false, "id": fmt.Sprintf("party-%d", now.UnixNano()), "payload": "",
				"resource": resource, "service": "parties", "timestamp": now.UnixMilli(), "version": item.ver,
			})
		}
	}
	srv.pushSocialWAMPUpdates()
}
