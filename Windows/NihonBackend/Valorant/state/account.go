package state

import "nihon/backend/Valorant/responses"

const zeroID = "00000000-0000-0000-0000-000000000000"

// Account is everything known about one player.
type Account struct {
	PUUID                 string                    `json:"puuid"`
	GameName              string                    `json:"gameName"`
	TagLine               string                    `json:"tagLine"`
	Region                string                    `json:"region,omitempty"`
	Locale                string                    `json:"locale,omitempty"`
	Version               string                    `json:"version,omitempty"`
	Platform              map[string]any            `json:"platform,omitempty"`
	Loadout               map[string]any            `json:"loadout"`
	Preferences           map[string]map[string]any `json:"preferences,omitempty"`
	OwnedItems            map[string][]string       `json:"ownedItems"`
	ActiveSpecialContract string                    `json:"activeSpecialContract"`
	VP                    int                       `json:"vp"`
	Radianite             int                       `json:"radianite"`
	KingdomCredits        int                       `json:"kingdomCredits"`
}

// fill completes a new or old account with the defaults.
func (a *Account) fill() {
	d := Defaults()
	or := func(dst *string, v string) {
		if *dst == "" {
			*dst = v
		}
	}
	or(&a.GameName, d.GameName)
	if a.TagLine == "" && len(a.PUUID) >= 4 {
		a.TagLine = a.PUUID[len(a.PUUID)-4:]
	}
	or(&a.Region, d.Region)
	or(&a.Locale, d.Locale)
	or(&a.Version, d.Version)
	or(&a.ActiveSpecialContract, zeroID)
	if a.Platform == nil {
		a.Platform = d.Platform
	}
	if a.OwnedItems == nil {
		a.OwnedItems = map[string][]string{}
	}
	if a.Preferences == nil {
		a.Preferences = map[string]map[string]any{}
	}
	if a.Loadout == nil {
		a.VP, a.Radianite, a.KingdomCredits = d.VP, d.Radianite, d.KingdomCredits
		_ = responses.Decode("player/loadout.json", map[string]any{
			"PUUID": a.PUUID, "CARD": d.PlayerCard, "TITLE": d.PlayerTitle, "LEVEL": d.Level,
		}, &a.Loadout)
	}
	NormalizeLoadout(a.Loadout, a.PUUID)
}

// NormalizeLoadout removes duplicate lowercase keys (such as "subject": null
// and uninitialized "version" sent by PUT /playerloadout) that otherwise
// overwrite PascalCase fields during UE4's case-insensitive JSON parsing.
func NormalizeLoadout(m map[string]any, puuid string) {
	if m == nil {
		return
	}
	for _, pair := range [][2]string{
		{"guns", "Guns"},
		{"sprays", "Sprays"},
		{"identity", "Identity"},
		{"incognito", "Incognito"},
	} {
		if v, ok := m[pair[0]]; ok {
			m[pair[1]] = v
			delete(m, pair[0])
		}
	}
	delete(m, "subject")
	delete(m, "version")
	if puuid != "" {
		m["Subject"] = puuid
	}
	switch v := m["Version"].(type) {
	case int:
		if v < 1 {
			m["Version"] = 1
		}
	case float64:
		if int(v) < 1 {
			m["Version"] = 1
		} else {
			m["Version"] = int(v)
		}
	default:
		m["Version"] = 1
	}
}
