package profile

type ImageContent struct {
	Width  int    `json:"Width"`
	Height int    `json:"Height"`
	URL    string `json:"URL"`
}

type NewsContent struct {
	Title                string         `json:"Title"`
	DescriptionHeader    string         `json:"DescriptionHeader"`
	Description          string         `json:"Description"`
	SubDescriptionHeader string         `json:"SubDescriptionHeader"`
	WebURL               string         `json:"WebURL"`
	CarName              string         `json:"CarName"`
	Image                []ImageContent `json:"Image"`
	Thumbnail            []ImageContent `json:"Thumbnail"`
	LinkType             string         `json:"LinkType"`
	InfoURL              string         `json:"InfoURL"`
	InfoButtonText       string         `json:"InfoButtonText"`
	EventFolderID        string         `json:"EventFolderID"`
	ShopID               int            `json:"ShopID"`
	ShopItemID           int            `json:"ShopItemID"`
	ProductID            int            `json:"ProductID"`
	CategoryID           int            `json:"CategoryID"`
	PlaylistId           int            `json:"PlaylistId"`
}

type NewsPlacement struct {
	TrackingId string `json:"TrackingId"`
}

type NewsTileData struct {
	ContentFields NewsContent     `json:"ContentFields"`
	Placements    []NewsPlacement `json:"Placements"`
}

type NewsState struct {
	ContentItems []NewsTileData `json:"ContentItems"`
}

func DefaultNews() NewsState {
	return NewsState{
		ContentItems: []NewsTileData{
			{
				ContentFields: NewsContent{
					Title:                "NIHON PRIVATE SERVER",
					DescriptionHeader:    "WELCOME TO NIHON",
					Description:          "Play Rocket League on Nihon with Unlock All cosmetics, Season 25 Rocket Pass, Quests, Item Shop, and custom local Gameserver hosting.",
					SubDescriptionHeader: "SEASON 25 LIVE",
					WebURL:               "https://github.com/Pumpppt/Nihon",
					CarName:              "",
					Image: []ImageContent{
						{
							Width:  1920,
							Height: 1080,
							URL:    "https://rl-cdn.psyonix.com/SpecialEvent/Images/Legends/Phase1/Legends_LTE_EventScreen_u6hO2ZNgSErn9nN748yl4A.jpg",
						},
					},
					Thumbnail: []ImageContent{
						{
							Width:  1920,
							Height: 1080,
							URL:    "https://rl-cdn.psyonix.com/SpecialEvent/Images/Nihon/nihon_image.png",
						},
					},
					LinkType:       "None",
					InfoURL:        "https://github.com/Pumpppt/Nihon",
					InfoButtonText: "LEARN MORE",
					EventFolderID:  "",
				},
				Placements: []NewsPlacement{
					{TrackingId: "nihon_welcome_s25"},
				},
			},
		},
	}
}
