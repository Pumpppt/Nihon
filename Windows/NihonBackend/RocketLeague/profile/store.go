package profile

import (
	"crypto/rand"
	"encoding/base64"
	"encoding/hex"
	"encoding/json"
	"fmt"
	"os"
	"path/filepath"
	"sync"
	"time"

	"nihon/backend/RocketLeague/config"
)

type EndpointInfo struct {
	Method      string `json:"method"`
	Path        string `json:"path"`
	Category    string `json:"category"`
	Description string `json:"description"`
	Hits        int64  `json:"hits"`
	LastStatus  int    `json:"lastStatus"`
	LastSeen    string `json:"lastSeen,omitempty"`
}

type RequestLogEntry struct {
	ID          int64   `json:"id"`
	Timestamp   string  `json:"timestamp"`
	Method      string  `json:"method"`
	Path        string  `json:"path"`
	Query       string  `json:"query,omitempty"`
	Status      int     `json:"status"`
	DurationMs  float64 `json:"durationMs"`
	ReqSize     int     `json:"reqSize"`
	RespSize    int     `json:"respSize"`
	ReqPreview  string  `json:"reqPreview,omitempty"`
	RespPreview string  `json:"respPreview,omitempty"`
	Category    string  `json:"category"`
}

type PlayerProfile struct {
	AccountID          string `json:"accountId"`
	ProductUserID      string `json:"productUserId"`
	OrganizationUserID string `json:"organizationUserId"`
	DisplayName        string `json:"displayName"`
	PreferredLanguage  string `json:"preferredLanguage"`
	Country            string `json:"country"`
	SessionID          string `json:"sessionId"`
	PsyToken           string `json:"psyToken"`
	PresenceStatus     string `json:"presenceStatus"`
	PresenceActivity   string `json:"presenceActivity"`
}

type SavedFile struct {
	Data         []byte
	LastModified time.Time
	Hash         string
}

type ConsoleSegment struct {
	Text  string `json:"text"`
	Color string `json:"color,omitempty"`
}

type ConsoleLine struct {
	ID       int64            `json:"id"`
	Segments []ConsoleSegment `json:"segments"`
}

type Store struct {
	Mu             sync.RWMutex
	StartedAt      time.Time
	BoundAddrVal   string
	Profile        PlayerProfile
	Endpoints      []*EndpointInfo
	EndpointByKey  map[string]*EndpointInfo
	Logs           []RequestLogEntry
	NextLogID      int64
	ConsoleLines   []ConsoleLine
	NextConsoleID  int64
	TotalRequests  int64
	ActiveWS       int64
	SavedFiles     map[string]*SavedFile
	AcceptedEulas  map[string]time.Time
	Cosmetics      config.CosmeticsConfig
	RocketPass     RocketPassState
	Shop           ShopCatalogueState
	Challenges     ChallengesState
	News           NewsState
	Club           *ClubDetails
	CustomProducts []ProductItem
	Accounts       map[string]*AccountRecord
	Friends        map[string]*FriendState
	ExchangeCodes  map[string]string
	PsySessions    map[string]string
}

func NewStore() *Store {
	s := &Store{
		StartedAt:     time.Now(),
		EndpointByKey: make(map[string]*EndpointInfo),
		Logs:          make([]RequestLogEntry, 0, 128),
		ConsoleLines:  make([]ConsoleLine, 0, 256),
		SavedFiles:    make(map[string]*SavedFile),
		Accounts:      make(map[string]*AccountRecord),
		Friends:       make(map[string]*FriendState),
		ExchangeCodes: make(map[string]string),
		PsySessions:   make(map[string]string),
		AcceptedEulas: map[string]time.Time{
			"epicgames_tos":               time.Now().UTC(),
			"VoiceReporting_RocketLeague": time.Now().UTC(),
		},
		Cosmetics:  config.DefaultCosmeticsConfig(),
		RocketPass: DefaultRocketPass(),
		Shop:       DefaultShopCatalogue(),
		Challenges: DefaultChallenges(),
		News:       DefaultNews(),
		Profile: PlayerProfile{
			AccountID:          "896ae9a556614a24a29d389149397d35",
			ProductUserID:      "0002b4b3768f43578d189888f900f724",
			OrganizationUserID: "00011f6fd59c4648a8224eea29a72e94",
			DisplayName:        "NihonPlayer",
			PreferredLanguage:  "fr",
			Country:            "FR",
			SessionID:          RandomHex(16),
			PsyToken:           MakeFakeJWT(map[string]any{"sub": "nihon", "env": "Prod"}),
			PresenceStatus:     "online",
			PresenceActivity:   "Main Menu",
		},
	}

	s.registerCatalog()
	s.loadOptionalJSONOverrides()
	s.loadSocialState()
	return s
}

func (s *Store) registerCatalog() {
	defs := []EndpointInfo{
		{Method: "GET", Path: "/sdk/v1/default", Category: "EOS SDK", Description: "EOS SDK default service routes & rate limits"},
		{Method: "GET", Path: "/sdk/v1/product/{productId}", Category: "EOS SDK", Description: "EOS SDK product-specific config"},
		{Method: "POST", Path: "/auth/v1/oauth/token", Category: "EOS Auth", Description: "EOS Connect client_credentials & external_auth token"},
		{Method: "POST", Path: "/epic/oauth/v2/token", Category: "EOS Auth", Description: "Epic Account Services OAuth2 token exchange"},
		{Method: "GET", Path: "/epic/oauth/v2/exchange", Category: "EOS Auth", Description: "Generate short-lived OAuth2 exchange code"},
		{Method: "GET", Path: "/epic/oauth/v2/tokenInfo", Category: "EOS Auth", Description: "Inspect active Epic OAuth2 access token"},
		{Method: "GET", Path: "/epic/id/v2/sdk/accounts", Category: "EOS Auth", Description: "Query Epic account profiles (v2 SDK)"},
		{Method: "GET", Path: "/epic/id/v1/accounts", Category: "EOS Auth", Description: "Query Epic account profiles (v1)"},
		{Method: "GET", Path: "/epic/id/v2/clientEula", Category: "EOS Auth", Description: "Required client EULA keys"},
		{Method: "POST", Path: "/user/v9/product-users/search", Category: "EOS Auth", Description: "Resolve ProductUserIDs to external accounts"},
		{Method: "POST", Path: "/publickey/v2/", Category: "EOS Auth", Description: "Register EOS Ed25519 client public key"},
		{Method: "POST", Path: "/publickey/v2/eas/", Category: "EOS Auth", Description: "Register EAS Ed25519 client public key"},
		{Method: "GET", Path: "/epic/friends/v1/{accountId}", Category: "EOS Social", Description: "Friends list, invites & privacy settings"},
		{Method: "GET", Path: "/epic/friends/v1/{accountId}/blocklist", Category: "EOS Social", Description: "Blocked users list"},
		{Method: "PATCH", Path: "/epic/presence/v1/{dep}/{accountId}/presence/{conn}", Category: "EOS Social", Description: "Update player online presence & activity"},
		{Method: "GET", Path: "/datastorage/v2/access/deployment/{dep}/private/{puid}/", Category: "EOS Storage", Description: "Cloud save file manifest & presigned URLs"},
		{Method: "PUT", Path: "/storage/{dep}/private/{puid}/{file}", Category: "EOS Storage", Description: "Upload RLSaveData / RLSettingsData"},
		{Method: "GET", Path: "/storage/{dep}/private/{puid}/{file}", Category: "EOS Storage", Description: "Download RLSaveData / RLSettingsData"},
		{Method: "GET", Path: "/stats/v1/{dep}/achievements/{puid}", Category: "EOS Stats", Description: "Player achievement progress"},
		{Method: "POST", Path: "/stats/v1/{dep}/achievements/{puid}/unlock", Category: "EOS Stats", Description: "Unlock player achievements"},
		{Method: "GET", Path: "/stats/v2/{dep}/definitions/achievements", Category: "EOS Stats", Description: "Achievement definitions catalog"},
		{Method: "GET", Path: "/epic/ecom/v3/identities/{accountId}/namespaces/{ns}/offers", Category: "EOS Store", Description: "Catalog offers for namespace"},
		{Method: "GET", Path: "/v1/epic-settings/public/users/{accountId}/values", Category: "Legal & KWS", Description: "KWS parental/chat/voice permission settings"},
		{Method: "GET", Path: "/eulatracking/api/eos/v1/agreements/{key}", Category: "Legal & KWS", Description: "EULA agreement text, history & acceptance"},
		{Method: "GET", Path: "/v2/Config/BattleCars/{build}/{env}/{platform}/{lang}/", Category: "PsyNet", Description: "Rocket League PsyNet static config bootstrap"},
		{Method: "POST", Path: "/rpc/Auth/AuthPlayer/v2", Category: "PsyNet", Description: "PsyNet player authentication & WebSocket URL"},
		{Method: "POST", Path: "/rpc/Products/GetPlayerProducts", Category: "PsyNet", Description: "Player inventory (Unlock All cosmetics 1..12000)"},
		{Method: "POST", Path: "/rpc/RocketPass/GetPlayerInfo", Category: "PsyNet", Description: "Season 25 Rocket Pass tier, XP & premium status"},
		{Method: "POST", Path: "/rpc/RocketPass/GetRewardContent", Category: "PsyNet", Description: "Season 25 Rocket Pass free & premium tier rewards"},
		{Method: "POST", Path: "/rpc/Shops/GetStandardShops", Category: "PsyNet", Description: "Item Shop tabs & active shop list"},
		{Method: "POST", Path: "/rpc/Shops/GetShopCatalogue", Category: "PsyNet", Description: "Item Shop randomized featured & daily catalogue"},
		{Method: "POST", Path: "/rpc/Shops/GetPlayerWallet", Category: "PsyNet", Description: "Player Credits (ID 13) & currency wallet"},
		{Method: "POST", Path: "/rpc/Shops/PurchaseItemFromShop", Category: "PsyNet", Description: "Purchase item from randomized shop"},
		{Method: "POST", Path: "/rpc/Clubs/CreateClub", Category: "PsyNet", Description: "Create a player club"},
		{Method: "POST", Path: "/rpc/Clubs/GetPlayerClubDetails", Category: "PsyNet", Description: "Get current player's club details"},
		{Method: "POST", Path: "/rpc/Challenges/GetChallengeDefault", Category: "PsyNet", Description: "Active Weekly, Season & Event quest folders and definitions"},
		{Method: "POST", Path: "/rpc/Challenges/PlayerProgress", Category: "PsyNet", Description: "Per-player quest progress & completion state"},
		{Method: "POST", Path: "/rpc/Challenges/CollectReward", Category: "PsyNet", Description: "Claim completed quest XP, Credits & Item rewards"},
		{Method: "POST", Path: "/rpc/CommunityNews/GetCommunityNews", Category: "PsyNet", Description: "In-game Community News tiles & announcements"},
		{Method: "WS", Path: "/ws/gc", Category: "PsyNet", Description: "PsyNet persistent WebSocket RPC connection"},
		{Method: "WS", Path: "/ws/gc2", Category: "PsyNet", Description: "PsyNet persistent WebSocket v2 RPC connection"},
		{Method: "POST", Path: "/telemetry/data/api/v1/public/data/clients", Category: "Telemetry", Description: "EOS client telemetry sink"},
		{Method: "POST", Path: "/telemetry/data/datarouter/api/v1/public/data", Category: "Telemetry", Description: "EOS datarouter telemetry sink"},
		{Method: "GET", Path: "/health", Category: "Dashboard", Description: "Backend health check & uptime"},
		{Method: "GET", Path: "/api/dashboard/state", Category: "Dashboard", Description: "Live dashboard state & request log JSON"},
	}

	for i := range defs {
		ep := defs[i]
		s.Endpoints = append(s.Endpoints, &ep)
		s.EndpointByKey[ep.Method+" "+ep.Path] = &ep
	}
}

func (s *Store) loadOptionalJSONOverrides() {
	exe, err := os.Executable()
	if err != nil {
		return
	}
	dir := filepath.Dir(exe)

	if data, err := os.ReadFile(filepath.Join(dir, "rocketpass.json")); err == nil {
		var rp RocketPassState
		if json.Unmarshal(data, &rp) == nil && rp.PassID > 0 {
			s.RocketPass = rp
		}
	}
	if data, err := os.ReadFile(filepath.Join(dir, "shop.json")); err == nil {
		var shop ShopCatalogueState
		if json.Unmarshal(data, &shop) == nil && len(shop.Catalogues) > 0 {
			s.Shop = shop
		}
	}
	if data, err := os.ReadFile(filepath.Join(dir, "challenges.json")); err == nil {
		var ch ChallengesState
		if json.Unmarshal(data, &ch) == nil && len(ch.Challenges) > 0 {
			ch.Progress = make(map[string]map[int]*ChallengeProgress)
			s.Challenges = ch
		}
	}
	if data, err := os.ReadFile(filepath.Join(dir, "news.json")); err == nil {
		var news NewsState
		if json.Unmarshal(data, &news) == nil && len(news.ContentItems) > 0 {
			s.News = news
		}
	}
}

func (s *Store) SetBoundAddr(addr string) {
	s.Mu.Lock()
	defer s.Mu.Unlock()
	s.BoundAddrVal = addr
}

func (s *Store) AddConsoleLine(segments ...ConsoleSegment) {
	s.Mu.Lock()
	defer s.Mu.Unlock()
	s.NextConsoleID++
	s.ConsoleLines = append(s.ConsoleLines, ConsoleLine{
		ID:       s.NextConsoleID,
		Segments: segments,
	})
	if len(s.ConsoleLines) > 500 {
		s.ConsoleLines = s.ConsoleLines[len(s.ConsoleLines)-500:]
	}
}

func (s *Store) GetConsoleLines() []ConsoleLine {
	s.Mu.RLock()
	defer s.Mu.RUnlock()
	out := make([]ConsoleLine, len(s.ConsoleLines))
	copy(out, s.ConsoleLines)
	return out
}

func (s *Store) ClearConsoleLines() {
	s.Mu.Lock()
	defer s.Mu.Unlock()
	s.ConsoleLines = s.ConsoleLines[:0]
}

func (s *Store) BoundAddr() string {
	s.Mu.RLock()
	defer s.Mu.RUnlock()
	if s.BoundAddrVal == "" {
		return "127.0.0.1:5595"
	}
	return s.BoundAddrVal
}

func (s *Store) RecordHit(catalogKey, category, method, path, query string, status int, dur time.Duration, reqBody, respBody []byte) {
	s.Mu.Lock()
	defer s.Mu.Unlock()

	s.TotalRequests++
	s.NextLogID++
	now := time.Now().Format("15:04:05.000")

	if ep, ok := s.EndpointByKey[catalogKey]; ok {
		ep.Hits++
		ep.LastStatus = status
		ep.LastSeen = now
	}

	entry := RequestLogEntry{
		ID:          s.NextLogID,
		Timestamp:   now,
		Method:      method,
		Path:        path,
		Query:       query,
		Status:      status,
		DurationMs:  float64(dur.Microseconds()) / 1000.0,
		ReqSize:     len(reqBody),
		RespSize:    len(respBody),
		ReqPreview:  previewBody(reqBody, 600),
		RespPreview: previewBody(respBody, 600),
		Category:    category,
	}

	const maxLogs = 120
	if len(s.Logs) >= maxLogs {
		copy(s.Logs, s.Logs[1:])
		s.Logs[maxLogs-1] = entry
	} else {
		s.Logs = append(s.Logs, entry)
	}
}

func (s *Store) ClearLogs() {
	s.Mu.Lock()
	defer s.Mu.Unlock()
	s.Logs = s.Logs[:0]
}

func (s *Store) AddWS(delta int64) {
	s.Mu.Lock()
	defer s.Mu.Unlock()
	s.ActiveWS += delta
}

func (s *Store) WalletCurrenciesLocked() []CurrencyAmount {
	credits := s.Cosmetics.Credits
	if credits > config.MaxWalletCredits {
		credits = config.MaxWalletCredits
	}
	return []CurrencyAmount{
		{ID: config.CurrencyCredits, CurrencyID: config.CurrencyCredits, Amount: credits},
		{ID: config.CurrencyEsportsTokens, CurrencyID: config.CurrencyEsportsTokens, Amount: 50000},
		{ID: config.CurrencyTournamentCredits, CurrencyID: config.CurrencyTournamentCredits, Amount: 50000},
	}
}

func (s *Store) Snapshot() map[string]any {
	s.Mu.RLock()
	defer s.Mu.RUnlock()

	eps := make([]EndpointInfo, 0, len(s.Endpoints))
	for _, ep := range s.Endpoints {
		eps = append(eps, *ep)
	}

	logs := make([]RequestLogEntry, len(s.Logs))
	for i := range s.Logs {
		logs[i] = s.Logs[len(s.Logs)-1-i]
	}

	files := make([]map[string]any, 0, len(s.SavedFiles))
	for k, f := range s.SavedFiles {
		files = append(files, map[string]any{
			"path":         k,
			"size":         len(f.Data),
			"hash":         f.Hash,
			"lastModified": f.LastModified.UTC().Format(time.RFC3339),
		})
	}

	items := s.AllShopItemsLocked()
	return map[string]any{
		"status":        "ok",
		"addr":          s.BoundAddrVal,
		"uptimeSeconds": int64(time.Since(s.StartedAt).Seconds()),
		"totalRequests": s.TotalRequests,
		"activeWS":      s.ActiveWS,
		"profile":       s.Profile,
		"endpoints":     eps,
		"logs":          logs,
		"savedFiles":    files,
		"cosmetics":     s.Cosmetics,
		"club":          s.Club,
		"rocketPass": map[string]any{
			"passId":      s.RocketPass.PassID,
			"seasonName":  s.RocketPass.SeasonName,
			"ownsPremium": s.RocketPass.OwnsPremium,
			"tier":        s.RocketPass.Tier,
			"maxTier":     s.RocketPass.MaxTier,
			"rewardCount": len(s.RocketPass.FreeRewards) + len(s.RocketPass.PremiumRewards),
		},
		"shop": map[string]any{
			"title":     s.Shop.Title,
			"seed":      s.Shop.Seed,
			"shopCount": len(s.Shop.Shops),
			"itemCount": len(items),
			"items":     items,
		},
	}
}

func previewBody(b []byte, limit int) string {
	if len(b) == 0 {
		return ""
	}
	n := len(b)
	if n > limit {
		n = limit
	}
	for i := 0; i < n; i++ {
		c := b[i]
		if c == 0 || (c < 0x20 && c != '\r' && c != '\n' && c != '\t') {
			return fmt.Sprintf("<binary %d bytes>", len(b))
		}
	}
	out := string(b[:n])
	if len(b) > limit {
		out += "..."
	}
	return out
}

func RandomHex(numBytes int) string {
	b := make([]byte, numBytes)
	_, _ = rand.Read(b)
	return hex.EncodeToString(b)
}

func MakeFakeJWT(claims map[string]any) string {
	header, _ := json.Marshal(map[string]any{
		"alg": "RS256",
		"typ": "JWT",
		"kid": "nihon-local-key",
	})
	payload, _ := json.Marshal(claims)
	sig := make([]byte, 32)
	_, _ = rand.Read(sig)
	enc := base64.RawURLEncoding
	return enc.EncodeToString(header) + "." + enc.EncodeToString(payload) + "." + enc.EncodeToString(sig)
}
