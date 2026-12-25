package remoting

func (srv *Server) sendInitialConversations(client *wampClient, topic string) {
	puuid := srv.owner(client)
	convs := srv.listConversations(puuid, "")
	if len(convs) == 0 {
		_ = client.sendJSON([]any{8, topic, map[string]any{
			"data":      map[string]any{"conversations": []any{}},
			"eventType": "Update",
			"uri":       "/chat/v6/conversations",
		}})
		return
	}
	for _, conv := range convs {
		cid, _ := conv["cid"].(string)
		_ = client.sendJSON([]any{8, topic, map[string]any{
			"data":      map[string]any{"conversations": []map[string]any{conv}},
			"eventType": "Create",
			"uri":       chatScopedURI("/chat/v6/conversations", cid),
		}})
	}
}

func (srv *Server) sendInitialParticipants(client *wampClient, topic string) {
	puuid := srv.owner(client)
	parts := srv.listParticipants(puuid, "")
	if len(parts) == 0 {
		_ = client.sendJSON([]any{8, topic, map[string]any{
			"data":      map[string]any{"participants": []any{}},
			"eventType": "Update",
			"uri":       "/chat/v5/participants",
		}})
		return
	}
	for _, part := range parts {
		cid, _ := part["cid"].(string)
		_ = client.sendJSON([]any{8, topic, map[string]any{
			"data":      map[string]any{"participants": []map[string]any{part}},
			"eventType": "Update",
			"uri":       chatScopedURI("/chat/v5/participants", cid),
		}})
	}
}
