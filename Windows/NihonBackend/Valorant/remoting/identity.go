package remoting

import (
	"encoding/base64"
	"net/http"
	"regexp"
	"strings"

	"nihon/backend/Valorant/state"
)

// identity is the account behind one game window.
type identity struct {
	puuid, gn, tl, partyID, ver, region, domain string
	lvl                                         int
	account                                     state.Account
}

func (srv *Server) profile(puuid string) identity {
	a := srv.State.Get(puuid)
	return identity{
		puuid: a.PUUID, gn: a.GameName, tl: a.TagLine, ver: a.Version, account: a,
		region: chatRegion, domain: chatDomain, lvl: state.Defaults().Level,
		partyID: srv.State.PartyID(a.PUUID),
	}
}

func (srv *Server) findProfile(targetID, gameName, gameTag string) (identity, bool) {
	a, ok := srv.State.Find(targetID, gameName, gameTag)
	if !ok {
		return identity{}, false
	}
	return srv.profile(a.PUUID), true
}

// pidOf is replaced in tests, which run every window in one process.
var pidOf = func(r *http.Request) uint32 { return clientPID(r.RemoteAddr) }

// CallerPUUID names the player behind a request. The client is trusted: its
// token wins, and the whole window (websocket included) follows that token.
func (srv *Server) CallerPUUID(r *http.Request) string {
	pid := pidOf(r)
	traceRequest(r)
	// A username sent by the game pins its window to that account, even if it
	// still holds a token issued before.
	if name := sentUsername(r); name != "" {
		puuid := srv.State.Login(name).PUUID
		srv.pin(pid, puuid)
		return puuid
	}
	if puuid := srv.pinned(pid); puuid != "" {
		return puuid
	}
	if claims, ok := state.ParseToken(r.Header.Get("Authorization")); ok {
		srv.State.Adopt(claims)
		srv.bind(pid, claims.Sub)
		return claims.Sub
	}
	if pid == 0 {
		return srv.State.Active()
	}
	srv.idMu.Lock()
	defer srv.idMu.Unlock()
	puuid, ok := srv.idByPID[pid]
	if !ok {
		puuid = srv.State.Active()
		srv.idByPID[pid] = puuid
	}
	return puuid
}

func (srv *Server) pin(pid uint32, puuid string) {
	if pid == 0 {
		return
	}
	srv.idMu.Lock()
	srv.pins[pid] = puuid
	srv.idMu.Unlock()
	srv.bind(pid, puuid)
}

func (srv *Server) pinned(pid uint32) string {
	srv.idMu.Lock()
	defer srv.idMu.Unlock()
	return srv.pins[pid]
}

// bind gives a process, and its open websockets, to a player.
func (srv *Server) bind(pid uint32, puuid string) {
	if pid == 0 {
		return
	}
	srv.idMu.Lock()
	changed := srv.idByPID[pid] != puuid
	srv.idByPID[pid] = puuid
	srv.idMu.Unlock()
	if !changed {
		return
	}
	moved := false
	srv.wampMu.Lock()
	for c := range srv.wampClients {
		if c.pid == pid && c.puuid != puuid {
			c.puuid, moved = puuid, true
		}
	}
	srv.wampMu.Unlock()
	if moved {
		srv.pushSocialWAMPUpdates()
	}
}

// owner is the player a websocket currently belongs to.
func (srv *Server) owner(c *wampClient) string {
	srv.wampMu.RLock()
	defer srv.wampMu.RUnlock()
	return c.puuid
}

var jwtShape = regexp.MustCompile(`eyJ[\w-]+\.[\w-]+\.[\w-]*`)

// xmppIdentity reads the player from the token sent in an <auth> stanza.
func (srv *Server) xmppIdentity(stanza string) (state.Account, bool) {
	token := jwtShape.FindString(stanza)
	if token == "" { // PLAIN mechanism: base64 of the credentials
		_, body, _ := strings.Cut(stanza, ">")
		body, _, _ = strings.Cut(body, "<")
		raw, _ := base64.StdEncoding.DecodeString(strings.TrimSpace(body))
		token = jwtShape.FindString(string(raw))
	}
	claims, ok := state.ParseToken(token)
	if !ok {
		return state.Account{}, false
	}
	srv.State.Adopt(claims)
	return srv.State.Get(claims.Sub), true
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
	srv.sendTo(puuid, topic, uri, "Update", data)
}

// removeFriend ends a friendship on both sides and updates both windows.
func (srv *Server) removeFriend(puuid, target string) {
	if target == "" {
		return
	}
	sharedSocialStore.RemoveRequestOrFriend(puuid, "", "", target, true)
	if other, ok := srv.findProfile(target, "", ""); ok {
		sharedSocialStore.RemoveRequestOrFriend(other.puuid, "", "", puuid, true)
	}
	srv.pushSocialWAMPUpdates()
}
