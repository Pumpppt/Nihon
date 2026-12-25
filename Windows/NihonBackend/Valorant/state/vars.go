package state

import (
	"encoding/json"
	"net"
	"net/http"
	"strings"
	"time"
)

// Origin is the address the client used to reach us. All URLs we hand out are
// built from it, so no host name is forced on the client.
func Origin(r *http.Request) (base, hostname string) {
	hostname, _, err := net.SplitHostPort(r.Host)
	if err != nil {
		hostname = r.Host
	}
	scheme := "https"
	if r.TLS == nil && (hostname == "127.0.0.1" || hostname == "localhost") {
		scheme = "http"
	}
	return scheme + "://" + r.Host, hostname
}

// Vars are the placeholders available to every response file.
func (s *State) Vars(a Account, r *http.Request, rmsPort int) map[string]any {
	d := Defaults()
	base, hostname := Origin(r)
	now := time.Now().UTC()
	at := func(days int) string { return now.AddDate(0, 0, days).Format(time.RFC3339) }
	lang, _, _ := strings.Cut(a.Locale, "_")
	v := map[string]any{
		"PUUID": a.PUUID, "NAME": a.GameName, "TAG": a.TagLine,
		"REGION": a.Region, "REGIONUP": strings.ToUpper(a.Region),
		"DEPLOY": a.Region + "1", "DEPLOYUP": strings.ToUpper(a.Region) + "1",
		"LOCALE": a.Locale, "LANG": lang, "COUNTRY": d.Country, "COUNTRYUP": strings.ToUpper(d.Country),
		"VERSION": a.Version, "BRANCH": d.Branch, "PLATFORM": a.Platform, "MACHINEID": s.MachineID(),
		"BASE": base, "HOSTNAME": hostname, "CHATPORT": d.ChatPort, "RMSPORT": rmsPort, "POD": d.GamePod,
		"LEVEL": d.Level, "XP": d.XP, "TIER": d.CompetitiveTier, "CARD": d.PlayerCard, "TITLE": d.PlayerTitle,
		"CREATEDMS": d.CreatedMs, "NOW": at(0), "TOMORROW": at(1), "MONTHAGO": at(-30), "FORTNIGHTAGO": at(-15),
		"TWOMONTHS": at(60), "HALFYEAR": at(180), "NOWMS": now.UnixMilli(), "EXPIRY": now.Unix() + 86400,
		"JTI": NewID(), "ACCESSTOKEN": a.AccessToken(base), "ENTTOKEN": a.EntitlementsToken(base),
		"PASTOKEN": a.AffinityToken(base),
	}
	if identity, ok := a.Loadout["Identity"].(map[string]any); ok {
		if card, ok := identity["PlayerCardID"].(string); ok {
			v["CARD"] = card
		}
		if title, ok := identity["PlayerTitleID"].(string); ok {
			v["TITLE"] = title
		}
	}
	return v
}

// Observe records what the client says about itself on any request.
func (s *State) Observe(puuid string, r *http.Request) Account {
	a := s.Get(puuid)
	version := strings.TrimSpace(r.Header.Get("X-Riot-ClientVersion"))
	var platform map[string]any
	if raw := r.Header.Get("X-Riot-ClientPlatform"); raw != "" {
		if b, err := decodeBase64(raw); err == nil {
			_ = json.Unmarshal(b, &platform)
		}
	}
	region := ""
	if rest, ok := strings.CutPrefix(r.URL.Path, "/v1/config/"); ok && len(rest) >= 2 && len(rest) <= 5 {
		region = strings.ToLower(rest)
	}
	locale, _ := strings.CutPrefix(r.URL.Path, "/patch-notes/v1/notes/")
	if locale == r.URL.Path || len(locale) != 5 {
		locale = ""
	}
	if (version == "" || version == a.Version) && (platform == nil || sameJSON(platform, a.Platform)) &&
		(region == "" || region == a.Region) && (locale == "" || locale == a.Locale) {
		return a
	}
	updated := s.Update(a.PUUID, func(a *Account) {
		if version != "" {
			a.Version = version
		}
		if platform != nil {
			a.Platform = platform
		}
		if region != "" {
			a.Region = region
		}
		if locale != "" {
			a.Locale = locale
		}
	})
	if version != "" {
		PartiesMu.Lock()
		if pid, ok := memberOf[updated.PUUID]; ok {
			if p := parties[pid]; p != nil && p["ClientVersion"] != version {
				p["ClientVersion"] = version
			}
		}
		PartiesMu.Unlock()
	}
	return updated
}
