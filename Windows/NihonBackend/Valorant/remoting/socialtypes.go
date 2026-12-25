package remoting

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
