// Package remoting plays the local Riot Client: HTTPS, websocket and XMPP.
package remoting

import (
	"sync"

	"nihon/backend/Valorant/routes"
	"nihon/backend/Valorant/state"
)

// The chat service domain is shared by every player on this server.
var (
	chatRegion = state.Defaults().Region + "1"
	chatDomain = chatRegion + ".pvp.net"
)

var sharedSocialStore = &SocialStore{accounts: map[string]*SocialAccountStore{}}

type Server struct {
	State         *state.State
	port          int
	wampMu        sync.RWMutex
	wampClients   map[*wampClient]struct{}
	chatMu        sync.Mutex
	chatMessages  map[string][]map[string]any // per player
	chatMsgSeq    int64
	conversations map[string]map[string]map[string]any // player -> cid
	meState       map[string]map[string]any
	socialPushMu  sync.Mutex
	idMu          sync.Mutex
	idByPID       map[uint32]string
	pins          map[uint32]string // accounts chosen by a username
}

func NewServer(s *state.State) *Server {
	srv := &Server{
		State:         s,
		wampClients:   map[*wampClient]struct{}{},
		conversations: map[string]map[string]map[string]any{},
		chatMessages:  map[string][]map[string]any{},
		meState:       map[string]map[string]any{},
		idByPID:       map[uint32]string{},
		pins:          map[uint32]string{},
	}
	routes.OnPartyChange = srv.partyChanged
	routes.OnMatchChange = srv.matchChanged
	migrateSocial(s, sharedSocialStore)
	return srv
}
