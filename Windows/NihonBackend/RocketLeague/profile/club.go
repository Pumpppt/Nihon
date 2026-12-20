package profile

type ClubMember struct {
	PlayerID       string `json:"PlayerID"`
	EpicPlayerID   string `json:"EpicPlayerID"`
	PlayerName     string `json:"PlayerName"`
	EpicPlayerName string `json:"EpicPlayerName"`
	RoleID         int    `json:"RoleID"`
}

type ClubDetails struct {
	ClubID          int64        `json:"ClubID"`
	ClubName        string       `json:"ClubName"`
	ClubTag         string       `json:"ClubTag"`
	PrimaryColor    int          `json:"PrimaryColor"`
	AccentColor     int          `json:"AccentColor"`
	OwnerPlayerID   string       `json:"OwnerPlayerID"`
	MotD            string       `json:"MotD"`
	Verified        bool         `json:"bVerified"`
	LastUpdatedTime int64        `json:"LastUpdatedTime"`
	EquippedTitle   string       `json:"EquippedTitle"`
	Badges          []any        `json:"Badges"`
	Members         []ClubMember `json:"Members"`
}
