package state

import (
	"encoding/base64"
	"encoding/json"
	"strings"
	"time"
)

func MakeFakeJWT(claims map[string]any) string {
	enc := base64.RawURLEncoding.EncodeToString
	hdr, _ := json.Marshal(map[string]any{"alg": "RS256", "typ": "JWT", "kid": "nihon-val"})
	pay, _ := json.Marshal(claims)
	return enc(hdr) + "." + enc(pay) + "." + enc([]byte("nihon-signature"))
}

// Claims is what we read from a client token. It is trusted as is: the
// signature is deliberately not checked.
type Claims struct {
	Sub  string `json:"sub"`
	Acct struct {
		GameName string `json:"game_name"`
		TagLine  string `json:"tag_line"`
	} `json:"acct"`
}

func ParseToken(token string) (Claims, bool) {
	var c Claims
	parts := strings.Split(strings.TrimPrefix(token, "Bearer "), ".")
	if len(parts) != 3 {
		return c, false
	}
	raw, err := base64.RawURLEncoding.DecodeString(strings.TrimRight(parts[1], "="))
	if err != nil || json.Unmarshal(raw, &c) != nil || c.Sub == "" {
		return c, false
	}
	c.Sub = SanitizeID(c.Sub)
	return c, true
}

// Adopt creates the account a client token describes, with its own name.
func (s *State) Adopt(c Claims) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.profiles[c.Sub] != nil {
		return
	}
	a := &Account{PUUID: c.Sub, GameName: c.Acct.GameName, TagLine: c.Acct.TagLine}
	a.fill()
	s.profiles[c.Sub] = a
	s.saveLocked()
}

func (a Account) sign(issuer string, extra map[string]any) string {
	now := time.Now().Unix()
	claims := map[string]any{"sub": a.PUUID, "iss": issuer, "iat": now, "exp": now + 86400, "jti": NewID()}
	for k, v := range extra {
		claims[k] = v
	}
	return MakeFakeJWT(claims)
}

func (a Account) AccessToken(issuer string) string {
	return a.sign(issuer, map[string]any{
		"aud": "valorant-client", "cid": "valorant-client", "ppid": a.PUUID,
		"scp":  []string{"openid", "offline_access", "account", "link", "lol_region", "email", "profile"},
		"dat":  map[string]any{"r": a.Region, "c": "valorant-client", "u": a.PUUID},
		"acct": map[string]any{"type": 0, "state": "ENABLED", "adm": false, "game_name": a.GameName, "tag_line": a.TagLine, "created_at": Defaults().CreatedMs},
		"aff":  map[string]any{"pbe": a.Region, "live": a.Region},
	})
}

func (a Account) EntitlementsToken(issuer string) string { return a.sign(issuer, nil) }

func (a Account) AffinityToken(issuer string) string {
	return a.sign(issuer, map[string]any{"affinities": map[string]any{"live": a.Region, "pbe": a.Region}})
}
