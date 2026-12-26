package profile

import (
	"crypto/md5"
	"crypto/rand"
	"encoding/base64"
	"encoding/hex"
	"encoding/json"
	"fmt"
	"os"
	"strings"
	"sync"
	"time"

	"nihon/backend/Fortnite/config"
)

type VariantEntry struct {
	Channel string   `json:"channel"`
	Active  string   `json:"active"`
	Owned   []string `json:"owned"`
}

type CosmeticItemState struct {
	TemplateID string         `json:"templateId"`
	Favorite   bool           `json:"favorite"`
	Archived   bool           `json:"archived"`
	Seen       bool           `json:"seen"`
	Variants   []VariantEntry `json:"variants,omitempty"`
}

type LockerLoadout struct {
	Name          string              `json:"name"`
	BannerIcon    string              `json:"bannerIcon"`
	BannerColor   string              `json:"bannerColor"`
	Slots         map[string][]string `json:"slots"` // Character, Backpack, Pickaxe, Glider, SkyDiveContrail, Dance (6), ItemWrap (7), LoadingScreen, MusicPack
	ActiveVariant map[string][]VariantEntry `json:"activeVariant,omitempty"`
}

type Account struct {
	AccountID         string `json:"accountId"`
	DisplayName       string `json:"displayName"`
	Email             string `json:"email"`
	ProductUserID     string `json:"productUserId"`
	Country           string `json:"country"`
	PreferredLanguage string `json:"preferredLanguage"`

	VBucks           int    `json:"vbucks"`
	Level            int    `json:"level"`
	XP               int    `json:"xp"`
	BattleStars      int    `json:"battleStars"`
	GoldBars         int    `json:"goldBars"`
	CrownWins        int    `json:"crownWins"`
	AffiliateName    string `json:"affiliateName"`
	MtxPlatform      string `json:"mtxPlatform"`
	ReceiveGifts     bool   `json:"receiveGifts"`
	MatchmakingKey   string `json:"matchmakingKey"`
	MatchmakingReg   string `json:"matchmakingRegion"`

	AthenaRev        int `json:"athenaRev"`
	CommonCoreRev    int `json:"commonCoreRev"`
	CommonPublicRev  int `json:"commonPublicRev"`
	CampaignRev      int `json:"campaignRev"`

	ActiveLoadoutID  string                        `json:"activeLoadoutId"`
	Loadouts         map[string]*LockerLoadout     `json:"loadouts"`
	LoadoutOrder     []string                      `json:"loadoutOrder"`
	RandomLoadout    bool                          `json:"randomLoadout"`
	Items            map[string]*CosmeticItemState `json:"items"`
	FavoriteIslands  []string                      `json:"favoriteIslands"`
	RecentIslands    []string                      `json:"recentIslands"`
	LockerV4Group    map[string]any                `json:"lockerV4Group,omitempty"`
	LockerV4Presets  map[string]any                `json:"lockerV4Presets,omitempty"`
	UserSettingsBlob map[string]string             `json:"userSettingsBlob,omitempty"` // filename -> base64
}

type TokenRecord struct {
	AccessToken  string
	RefreshToken string
	AccountID    string
	DisplayName  string
	ClientID     string
	Scope        string
	ExpiresAt    time.Time
}

type MatchmakingSession struct {
	ID                string         `json:"id"`
	OwnerID           string         `json:"ownerId"`
	OwnerName         string         `json:"ownerName"`
	ServerName        string         `json:"serverName"`
	ServerAddress     string         `json:"serverAddress"`
	ServerPort        int            `json:"serverPort"`
	MaxPublicPlayers  int            `json:"maxPublicPlayers"`
	OpenPublicPlayers int            `json:"openPublicPlayers"`
	MaxPrivatePlayers int            `json:"maxPrivatePlayers"`
	OpenPrivatePlayers int           `json:"openPrivatePlayers"`
	Playlist          string         `json:"playlist"`
	Region            string         `json:"region"`
	CustomKey         string         `json:"customKey"`
	SessionKey        string         `json:"sessionKey"`
	MatchID           string         `json:"matchId"`
	CreatedAt         time.Time      `json:"createdAt"`
	Attributes        map[string]any `json:"attributes"`
	PublicPlayers     []string       `json:"publicPlayers"`
	PrivatePlayers    []string       `json:"privatePlayers"`
}

type MatchmakingTicket struct {
	TicketID  string
	AccountID string
	Playlist  string
	Region    string
	CustomKey string
	BuildID   string
	SessionID string
	MatchID   string
	CreatedAt time.Time
}

type PartyMember struct {
	AccountID  string            `json:"account_id"`
	Meta       map[string]string `json:"meta"`
	Connections []map[string]any `json:"connections"`
	Revision   int               `json:"revision"`
	UpdatedAt  string            `json:"updated_at"`
	JoinedAt   string            `json:"joined_at"`
	Role       string            `json:"role"`
}

type Party struct {
	ID         string                 `json:"id"`
	CreatedAt  string                 `json:"created_at"`
	UpdatedAt  string                 `json:"updated_at"`
	Config     map[string]any         `json:"config"`
	Members    map[string]*PartyMember `json:"members"`
	Meta       map[string]string      `json:"meta"`
	Invites    []map[string]any       `json:"invites"`
	Revision   int                    `json:"revision"`
}

type FriendEntry struct {
	AccountID string `json:"accountId"`
	Status    string `json:"status"`
	Direction string `json:"direction"`
	Created   string `json:"created"`
	Favorite  bool   `json:"favorite"`
	Alias     string `json:"alias"`
	Note      string `json:"note"`
}

type Store struct {
	Mu sync.RWMutex

	StartedAt      time.Time
	boundAddr      string
	GameserverIP   string
	GameserverPort int
	DefaultAccID   string

	Accounts      map[string]*Account
	Tokens        map[string]*TokenRecord
	ExchangeCodes map[string]string
	Sessions      map[string]*MatchmakingSession
	Tickets       map[string]*MatchmakingTicket
	Parties       map[string]*Party
	UserParty     map[string]string // accountId -> partyId
	Friends       map[string][]*FriendEntry
	Blocklist     map[string][]string
}

func NewStore() *Store {
	s := &Store{
		StartedAt:      time.Now(),
		boundAddr:      "127.0.0.1:5595",
		GameserverIP:   config.DefaultGameserverIP,
		GameserverPort: config.DefaultGameserverPort,
		DefaultAccID:   config.DefaultAccountID,
		Accounts:       make(map[string]*Account),
		Tokens:         make(map[string]*TokenRecord),
		ExchangeCodes:  make(map[string]string),
		Sessions:       make(map[string]*MatchmakingSession),
		Tickets:        make(map[string]*MatchmakingTicket),
		Parties:        make(map[string]*Party),
		UserParty:      make(map[string]string),
		Friends:        make(map[string][]*FriendEntry),
		Blocklist:      make(map[string][]string),
	}
	s.loadLocked()
	if _, ok := s.Accounts[s.DefaultAccID]; !ok {
		acc := NewDefaultAccount(config.DefaultAccountID, config.DefaultDisplayName)
		s.Accounts[acc.AccountID] = acc
	}
	return s
}

func (s *Store) SetBoundAddr(addr string) {
	s.Mu.Lock()
	defer s.Mu.Unlock()
	if addr != "" {
		s.boundAddr = addr
	}
}

func (s *Store) BoundAddr() string {
	s.Mu.RLock()
	defer s.Mu.RUnlock()
	if s.boundAddr == "" {
		return "127.0.0.1:5595"
	}
	return s.boundAddr
}

func (s *Store) SetDefaultProfile(displayName, accountID string) *Account {
	s.Mu.Lock()
	defer s.Mu.Unlock()
	dn := strings.TrimSpace(displayName)
	aid := strings.TrimSpace(accountID)
	if aid == "" {
		if dn != "" {
			if existing := s.findByDisplayNameLocked(dn); existing != nil {
				aid = existing.AccountID
			} else {
				aid = s.DefaultAccID
			}
		} else {
			aid = s.DefaultAccID
		}
	}
	acc := s.GetOrCreateAccountLocked(aid, dn)
	if dn != "" {
		acc.DisplayName = dn
		acc.Email = strings.ToLower(strings.ReplaceAll(dn, " ", "")) + "@nihon.local"
	}
	s.DefaultAccID = acc.AccountID
	s.saveLocked()
	return acc
}

func (s *Store) findByDisplayNameLocked(dn string) *Account {
	for _, a := range s.Accounts {
		if strings.EqualFold(a.DisplayName, dn) {
			return a
		}
	}
	return nil
}

func (s *Store) GetOrCreateAccountLocked(accountID, displayName string) *Account {
	aid := strings.TrimSpace(accountID)
	if aid == "" {
		if displayName != "" {
			if found := s.findByDisplayNameLocked(displayName); found != nil {
				return found
			}
			aid = DeterministicAccountID(displayName)
		} else {
			aid = s.DefaultAccID
		}
	}
	if acc, ok := s.Accounts[aid]; ok {
		if displayName != "" && acc.DisplayName == "" {
			acc.DisplayName = displayName
		}
		EnsureDefaultCosmetics(acc)
		return acc
	}
	dn := strings.TrimSpace(displayName)
	if dn == "" {
		dn = config.DefaultDisplayName
	}
	acc := NewDefaultAccount(aid, dn)
	s.Accounts[aid] = acc
	return acc
}

func (s *Store) DefaultAccountLocked() *Account {
	return s.GetOrCreateAccountLocked(s.DefaultAccID, config.DefaultDisplayName)
}

func (s *Store) Save() {
	s.Mu.Lock()
	defer s.Mu.Unlock()
	s.saveLocked()
}

func (s *Store) SaveLocked() {
	s.saveLocked()
}

type persistedState struct {
	DefaultAccID   string              `json:"defaultAccountId"`
	GameserverIP   string              `json:"gameserverIp"`
	GameserverPort int                 `json:"gameserverPort"`
	Accounts       map[string]*Account `json:"accounts"`
}

func (s *Store) saveLocked() {
	ps := persistedState{
		DefaultAccID:   s.DefaultAccID,
		GameserverIP:   s.GameserverIP,
		GameserverPort: s.GameserverPort,
		Accounts:       s.Accounts,
	}
	data, err := json.MarshalIndent(ps, "", "  ")
	if err != nil {
		return
	}
	_ = os.WriteFile(config.DefaultPersistFile, data, 0644)
}

func (s *Store) loadLocked() {
	data, err := os.ReadFile(config.DefaultPersistFile)
	if err != nil {
		return
	}
	var ps persistedState
	if err := json.Unmarshal(data, &ps); err != nil {
		return
	}
	if ps.DefaultAccID != "" {
		s.DefaultAccID = ps.DefaultAccID
	}
	if ps.GameserverIP != "" {
		s.GameserverIP = ps.GameserverIP
	}
	if ps.GameserverPort > 0 {
		s.GameserverPort = ps.GameserverPort
	}
	for id, acc := range ps.Accounts {
		if acc == nil {
			continue
		}
		if acc.AccountID == "" {
			acc.AccountID = id
		}
		EnsureDefaultCosmetics(acc)
		s.Accounts[acc.AccountID] = acc
	}
}

func RandomHex(nBytes int) string {
	b := make([]byte, nBytes)
	_, _ = rand.Read(b)
	return hex.EncodeToString(b)
}

func DeterministicAccountID(name string) string {
	sum := md5.Sum([]byte("nihon-fn:" + strings.ToLower(strings.TrimSpace(name))))
	return hex.EncodeToString(sum[:])
}

func DeterministicPUID(accountID string) string {
	sum := md5.Sum([]byte("nihon-fn-puid:" + accountID))
	return hex.EncodeToString(sum[:])
}

func MakeJWT(claims map[string]any) string {
	header := base64.RawURLEncoding.EncodeToString([]byte(`{"alg":"HS256","typ":"JWT"}`))
	payloadBytes, _ := json.Marshal(claims)
	payload := base64.RawURLEncoding.EncodeToString(payloadBytes)
	sig := base64.RawURLEncoding.EncodeToString([]byte("nihon-fortnite-signature-" + RandomHex(8)))
	return header + "." + payload + "." + sig
}

func ParseJWTSub(raw string) string {
	raw = strings.TrimSpace(raw)
	if raw == "" {
		return ""
	}
	low := strings.ToLower(raw)
	if strings.HasPrefix(low, "bearer ") {
		raw = strings.TrimSpace(raw[7:])
	}
	if strings.HasPrefix(low, "eg1~") {
		raw = raw[4:]
	}
	parts := strings.Split(raw, ".")
	if len(parts) < 2 {
		return ""
	}
	dec, err := base64.RawURLEncoding.DecodeString(parts[1])
	if err != nil {
		dec, err = base64.URLEncoding.DecodeString(parts[1])
		if err != nil {
			return ""
		}
	}
	var m map[string]any
	if err := json.Unmarshal(dec, &m); err != nil {
		return ""
	}
	if sub, ok := m["sub"].(string); ok && sub != "" {
		return sub
	}
	if aid, ok := m["account_id"].(string); ok && aid != "" {
		return aid
	}
	return ""
}

func NowISO() string {
	return time.Now().UTC().Format("2006-01-02T15:04:05.000Z")
}

func FutureISO(d time.Duration) string {
	return time.Now().UTC().Add(d).Format("2006-01-02T15:04:05.000Z")
}

func (s *Store) CreateOrGetSessionLocked(playlist, region, customKey string) *MatchmakingSession {
	if playlist == "" {
		playlist = "playlist_defaultsolo"
	}
	if region == "" {
		region = "EU"
	}
	for _, sess := range s.Sessions {
		if strings.EqualFold(sess.Playlist, playlist) && strings.EqualFold(sess.Region, region) && sess.CustomKey == customKey {
			return sess
		}
	}
	sid := RandomHex(16)
	mid := RandomHex(16)
	skey := strings.ToUpper(RandomHex(16))
	sess := &MatchmakingSession{
		ID:                 sid,
		OwnerID:            strings.ToUpper(RandomHex(16)),
		OwnerName:          "[DS]nihon-gameserver-01",
		ServerName:         "[DS]nihon-gameserver-01",
		ServerAddress:      s.GameserverIP,
		ServerPort:         s.GameserverPort,
		MaxPublicPlayers:   100,
		OpenPublicPlayers:  99,
		MaxPrivatePlayers:  0,
		OpenPrivatePlayers: 0,
		Playlist:           playlist,
		Region:             region,
		CustomKey:          customKey,
		SessionKey:         skey,
		MatchID:            mid,
		CreatedAt:          time.Now().UTC(),
		PublicPlayers:      []string{},
		PrivatePlayers:     []string{},
		Attributes: map[string]any{
			"REGION_s":                region,
			"GAMEMODE_s":              "FORTATHENA",
			"ALLOWBROADCASTING_b":     true,
			"SUBREGION_s":             "GB",
			"DCID_s":                  "NIHON-DC",
			"tenant_s":                "Fortnite",
			"MATCHMAKINGPOOL_s":       "Any",
			"STORMSHIELDDEFENSETYPE_i": 0,
			"HOTFIXVERSION_i":         0,
			"PLAYLISTNAME_s":          strings.ToUpper(playlist),
			"SESSIONKEY_s":            skey,
			"TENANT_s":                "Fortnite",
			"BEACONPORT_i":            config.DefaultBeaconPort,
		},
	}
	s.Sessions[sid] = sess
	return sess
}

func (s *Store) ResolveAccountIDFromAuthLocked(authHeader string) string {
	if sub := ParseJWTSub(authHeader); sub != "" {
		return sub
	}
	tok := strings.TrimSpace(authHeader)
	if strings.HasPrefix(strings.ToLower(tok), "bearer ") {
		tok = strings.TrimSpace(tok[7:])
	}
	if rec, ok := s.Tokens[tok]; ok && rec.AccountID != "" {
		return rec.AccountID
	}
	return s.DefaultAccID
}

func (s *Store) IssueTokenLocked(acc *Account, clientID, scope string, v2 bool) *TokenRecord {
	if clientID == "" {
		clientID = config.DefaultClientID
	}
	if scope == "" {
		scope = "basic_profile friends_list openid presence"
	}
	now := time.Now().UTC()
	exp := now.Add(8 * time.Hour)
	accessClaims := map[string]any{
		"sub":   acc.AccountID,
		"dn":    acc.DisplayName,
		"clid":  clientID,
		"appid": config.DefaultAppID,
		"scp":   scope,
		"iat":   now.Unix(),
		"exp":   exp.Unix(),
		"jti":   RandomHex(16),
	}
	refreshClaims := map[string]any{
		"sub": acc.AccountID,
		"typ": "refresh",
		"iat": now.Unix(),
		"exp": now.Add(24 * time.Hour).Unix(),
		"jti": RandomHex(16),
	}
	access := MakeJWT(accessClaims)
	if !v2 {
		access = "eg1~" + access
	}
	refresh := MakeJWT(refreshClaims)
	if !v2 {
		refresh = "eg1~" + refresh
	}
	rec := &TokenRecord{
		AccessToken:  access,
		RefreshToken: refresh,
		AccountID:    acc.AccountID,
		DisplayName:  acc.DisplayName,
		ClientID:     clientID,
		Scope:        scope,
		ExpiresAt:    exp,
	}
	s.Tokens[access] = rec
	s.Tokens[refresh] = rec
	return rec
}

func FormatSessionJSON(sess *MatchmakingSession) map[string]any {
	return map[string]any{
		"id":                             sess.ID,
		"ownerId":                        sess.OwnerID,
		"ownerName":                      sess.OwnerName,
		"serverName":                     sess.ServerName,
		"serverAddress":                  sess.ServerAddress,
		"serverPort":                     sess.ServerPort,
		"maxPublicPlayers":               sess.MaxPublicPlayers,
		"openPublicPlayers":              sess.OpenPublicPlayers,
		"maxPrivatePlayers":              sess.MaxPrivatePlayers,
		"openPrivatePlayers":             sess.OpenPrivatePlayers,
		"attributes":                     sess.Attributes,
		"publicPlayers":                  sess.PublicPlayers,
		"privatePlayers":                 sess.PrivatePlayers,
		"totalPlayers":                   len(sess.PublicPlayers),
		"allowJoinInProgress":            false,
		"shouldAdvertise":                false,
		"isDedicated":                    false,
		"usesStats":                      false,
		"allowInvites":                   false,
		"usesPresence":                   false,
		"allowJoinViaPresence":           true,
		"allowJoinViaPresenceFriendsOnly": false,
		"buildUniqueId":                  fmt.Sprintf("%d", 1),
		"lastUpdated":                    NowISO(),
		"started":                        false,
	}
}
