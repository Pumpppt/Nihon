package state

import (
	"encoding/json"
	"sync"

	"nihon/backend/Valorant/responses"
)

// Settings are the fallbacks used until the client says otherwise.
// They live in responses/config/defaults.json.
type Settings struct {
	GameName        string         `json:"gameName"`
	Region          string         `json:"region"`
	Locale          string         `json:"locale"`
	Country         string         `json:"country"`
	Version         string         `json:"version"`
	LegacyPrefix    string         `json:"legacyPrefix"`
	Branch          string         `json:"branch"`
	VP              int            `json:"vp"`
	Radianite       int            `json:"radianite"`
	KingdomCredits  int            `json:"kingdomCredits"`
	Level           int            `json:"level"`
	XP              int            `json:"xp"`
	CompetitiveTier int            `json:"competitiveTier"`
	PlayerCard      string         `json:"playerCard"`
	PlayerTitle     string         `json:"playerTitle"`
	GamePod         string         `json:"gamePod"`
	ChatPort        int            `json:"chatPort"`
	MaxPartySize    int            `json:"maxPartySize"`
	CreatedMs       int64          `json:"createdMs"`
	Platform        map[string]any `json:"platform"`
}

var Defaults = sync.OnceValue(func() Settings {
	var s Settings
	_ = json.Unmarshal(responses.Load("config/defaults.json"), &s)
	return s
})
