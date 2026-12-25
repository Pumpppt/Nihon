package remoting

import (
	"encoding/json"
	"nihon/backend/Valorant/responses"
)

func (srv *Server) sendInitialWAMPEvent(client *wampClient, topic string) {
	id := srv.profile(srv.owner(client))
	puuid, gn, tl, partyID, ver, lvl := id.puuid, id.gn, id.tl, id.partyID, id.ver, id.lvl
	accessTok := id.account.AccessToken(chatDomain)

	var uri string
	var data any
	switch topic {
	case "OnJsonApiEvent_chat_v1_session":
		uri = "/chat/v1/session"
		data = json.RawMessage(responses.Render("chat/session.json", map[string]any{
			"NAME": gn, "TAG": tl, "PUUID": puuid, "DEPLOY": id.region,
		}))
	case "OnJsonApiEvent_chat_v2_me":
		uri = "/chat/v2/me"
		data = srv.buildMePayload(puuid, gn, tl)
	case "OnJsonApiEvent_chat_v4_presences":
		uri = "/chat/v4/presences"
		data = srv.buildPresencesPayload(puuid, gn, tl, partyID, ver, lvl)
	case "OnJsonApiEvent_chat_v3_friends":
		uri = "/chat/v3/friends"
		data = srv.buildFriendsPayload(puuid, gn, tl)
	case "OnJsonApiEvent_chat_v4_friends":
		uri = "/chat/v4/friends"
		data = srv.buildFriendsPayload(puuid, gn, tl)
	case "OnJsonApiEvent_chat_v4_friendrequests":
		uri = "/chat/v4/friendrequests"
		data = srv.buildFriendRequestsPayload(puuid, gn, tl)
	case "OnJsonApiEvent_chat_v4_blocked":
		uri = "/chat/v4/blocked"
		data = map[string]any{"blocked": []any{}}
	case "OnJsonApiEvent_chat_v6_conversations":
		srv.sendInitialConversations(client, topic)
		return
	case "OnJsonApiEvent_chat_v5_participants":
		srv.sendInitialParticipants(client, topic)
		return
	case "OnJsonApiEvent_chat_v1_settings":
		uri = "/chat/v1/settings"
		data = json.RawMessage(responses.Load("chat/settings.json"))
	case "OnJsonApiEvent_riot-messaging-service_v1_session":
		uri = "/riot-messaging-service/v1/session"
		data = map[string]any{"state": "CONNECTED", "token": accessTok, "subject": puuid}
	default:
		return
	}
	_ = client.sendJSON([]any{8, topic, map[string]any{"data": data, "eventType": "Update", "uri": uri}})
}
