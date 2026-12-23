package remoting

import (
	"encoding/base64"
	"encoding/json"
	"net/http"
	"strings"

	"nihon/backend/Valorant/state"
)

// identity is the account behind one game window. state.State only holds the
// most recent login, so it cannot be used to tell two open windows apart.
type identity struct {
	puuid, gn, tl, partyID, ver, region string
	lvl                                 int
}

// identify binds a client process to the account that was active the first time
// it connected, and keeps returning that account afterwards.
func (srv *Server) identify(remoteAddr string) identity {
	s := srv.State
	s.Mu.RLock()
	active := s.PUUID
	s.Mu.RUnlock()

	pid := clientPID(remoteAddr)
	if pid == 0 {
		return srv.profile(active)
	}
	srv.idMu.Lock()
	puuid, ok := srv.idByPID[pid]
	if !ok {
		puuid = active
		srv.idByPID[pid] = puuid
	}
	srv.idMu.Unlock()
	return srv.profile(puuid)
}

func (srv *Server) profile(puuid string) identity {
	s := srv.State
	s.Mu.RLock()
	defer s.Mu.RUnlock()
	id := identity{puuid: puuid, gn: s.GameName, tl: s.TagLine, partyID: s.PartyID, ver: s.Version, region: s.Region, lvl: s.AccountLevel}
	if p := s.Profiles[puuid]; puuid != s.PUUID && p != nil {
		id.gn, id.tl = p.GameName, p.TagLine
	}
	id.partyID = state.PartyID(puuid, s.Version)
	return id
}

func (id identity) tokens() (access, entitlements string) {
	tmp := &state.State{PUUID: id.puuid, GameName: id.gn, TagLine: id.tl, Region: id.region}
	return tmp.AccessToken(), tmp.EntitlementsToken()
}

// findProfile looks up an existing player by PUUID or Riot ID. The client may
// also send a shortened PUUID as the name, with "????" as the tag.
func (srv *Server) findProfile(targetID, gameName, gameTag string) (identity, bool) {
	s := srv.State
	s.Mu.RLock()
	ids := []string{s.PUUID}
	for k := range s.Profiles {
		ids = append(ids, k)
	}
	s.Mu.RUnlock()

	wantID, wantName := stripPID(targetID), strings.ToLower(strings.TrimSpace(gameName))
	for _, k := range ids {
		p := srv.profile(k)
		switch {
		case wantID != "" && stripPID(p.puuid) == wantID,
			wantName != "" && normalizeRiotKey(p.gn, p.tl) == normalizeRiotKey(gameName, gameTag),
			(gameTag == "" || gameTag == "????") && len(wantName) >= 8 && strings.HasPrefix(stripPID(p.puuid), wantName):
			return p, true
		}
	}
	return identity{}, false
}

func (srv *Server) isOnline(puuid string) bool {
	srv.wampMu.RLock()
	defer srv.wampMu.RUnlock()
	for c := range srv.wampClients {
		if stripPID(c.puuid) == stripPID(puuid) {
			return true
		}
	}
	return false
}

func (srv *Server) emitTo(puuid, topic, uri string, data any) {
	srv.wampMu.RLock()
	var mine []*wampClient
	for c := range srv.wampClients {
		if c.puuid == puuid {
			mine = append(mine, c)
		}
	}
	srv.wampMu.RUnlock()
	for _, c := range mine {
		c.emit(topic, uri, "Update", data)
	}
}

// CallerPUUID names the player behind a game-server request: from the access
// token we issued to them, otherwise from their process.
func (srv *Server) CallerPUUID(r *http.Request) string {
	parts := strings.Split(strings.TrimPrefix(r.Header.Get("Authorization"), "Bearer "), ".")
	if len(parts) == 3 {
		var claims struct {
			Sub string `json:"sub"`
		}
		if b, err := base64.RawURLEncoding.DecodeString(parts[1]); err == nil && json.Unmarshal(b, &claims) == nil && claims.Sub != "" {
			return claims.Sub
		}
	}
	return srv.identify(r.RemoteAddr).puuid
}

// removeFriend ends a friendship on both sides and updates both windows.
func (srv *Server) removeFriend(puuid, gn, tl, target string) {
	if target == "" {
		return
	}
	sharedSocialStore.RemoveRequestOrFriend(puuid, gn, tl, target, true)
	if other, ok := srv.findProfile(target, "", ""); ok {
		sharedSocialStore.RemoveRequestOrFriend(other.puuid, other.gn, other.tl, puuid, true)
	}
	srv.pushSocialWAMPUpdates()
}
