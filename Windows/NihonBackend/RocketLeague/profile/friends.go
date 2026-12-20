package profile

import (
	"crypto/md5"
	"encoding/base64"
	"encoding/hex"
	"encoding/json"
	"os"
	"path/filepath"
	"sort"
	"strings"
	"time"
)

type persistedSocial struct {
	Accounts map[string]*AccountRecord `json:"accounts"`
	Friends  map[string]*FriendState   `json:"friends"`
}

func socialStatePath() string {
	exe, err := os.Executable()
	if err != nil {
		return ""
	}
	return filepath.Join(filepath.Dir(exe), "nihon_social.json")
}

func (s *Store) loadSocialState() {
	p := socialStatePath()
	if p == "" {
		return
	}
	data, err := os.ReadFile(p)
	if err != nil {
		return
	}
	var ps persistedSocial
	if err := json.Unmarshal(data, &ps); err != nil {
		return
	}
	if ps.Accounts != nil {
		s.Accounts = ps.Accounts
	}
	if ps.Friends != nil {
		for k, fs := range ps.Friends {
			if fs == nil {
				continue
			}
			if fs.Friends == nil {
				fs.Friends = make(map[string]string)
			}
			if fs.Incoming == nil {
				fs.Incoming = make(map[string]string)
			}
			if fs.Outgoing == nil {
				fs.Outgoing = make(map[string]string)
			}
			s.Friends[k] = fs
		}
	}
}

func (s *Store) saveSocialStateLocked() {
	p := socialStatePath()
	if p == "" {
		return
	}
	data, err := json.MarshalIndent(persistedSocial{
		Accounts: s.Accounts,
		Friends:  s.Friends,
	}, "", "  ")
	if err != nil {
		return
	}
	_ = os.WriteFile(p, data, 0644)
}

type AccountRecord struct {
	AccountID          string         `json:"accountId"`
	ProductUserID      string         `json:"productUserId"`
	OrganizationUserID string         `json:"organizationUserId"`
	DisplayName        string         `json:"displayName"`
	PreferredLanguage  string         `json:"preferredLanguage"`
	Country            string         `json:"country"`
	PresenceStatus     string         `json:"presenceStatus"`
	PresenceActivity   string         `json:"presenceActivity"`
	PresenceConnID     string         `json:"-"`
	PresenceProps      map[string]any `json:"-"`
}

type FriendState struct {
	Friends  map[string]string
	Incoming map[string]string
	Outgoing map[string]string
}

func newFriendState() *FriendState {
	return &FriendState{
		Friends:  make(map[string]string),
		Incoming: make(map[string]string),
		Outgoing: make(map[string]string),
	}
}

func DeterministicAccountID(displayName string) string {
	sum := md5.Sum([]byte("account:" + strings.ToLower(strings.TrimSpace(displayName))))
	return hex.EncodeToString(sum[:])
}

func DeterministicPUID(accountID string) string {
	if accountID == "896ae9a556614a24a29d389149397d35" {
		return "0002b4b3768f43578d189888f900f724"
	}
	sum := md5.Sum([]byte("puid:" + accountID))
	return "0002" + hex.EncodeToString(sum[:])[:28]
}

func DeterministicOrgUserID(accountID string) string {
	if accountID == "896ae9a556614a24a29d389149397d35" {
		return "00011f6fd59c4648a8224eea29a72e94"
	}
	sum := md5.Sum([]byte("org:" + accountID))
	return "0001" + hex.EncodeToString(sum[:])[:28]
}

func ParseJWTSub(token string) string {
	token = strings.TrimSpace(token)
	if strings.HasPrefix(strings.ToLower(token), "bearer ") {
		token = strings.TrimSpace(token[7:])
	}
	parts := strings.Split(token, ".")
	if len(parts) < 2 {
		return ""
	}
	payload, err := base64.RawURLEncoding.DecodeString(parts[1])
	if err != nil {
		return ""
	}
	var claims map[string]any
	if err := json.Unmarshal(payload, &claims); err != nil {
		return ""
	}
	if sub, ok := claims["sub"].(string); ok {
		return sub
	}
	return ""
}

func (s *Store) UpsertAccountLocked(accountID, displayName string) *AccountRecord {
	accountID = strings.TrimSpace(accountID)
	displayName = strings.TrimSpace(displayName)
	if accountID == "" {
		accountID = s.Profile.AccountID
	}
	if s.Accounts == nil {
		s.Accounts = make(map[string]*AccountRecord)
	}
	rec, ok := s.Accounts[accountID]
	if !ok {
		if displayName == "" {
			displayName = accountID
		}
		rec = &AccountRecord{
			AccountID:          accountID,
			ProductUserID:      DeterministicPUID(accountID),
			OrganizationUserID: DeterministicOrgUserID(accountID),
			DisplayName:        displayName,
			PreferredLanguage:  "fr",
			Country:            "FR",
			PresenceStatus:     "online",
			PresenceActivity:   "Main Menu",
		}
		s.Accounts[accountID] = rec
		s.saveSocialStateLocked()
		return rec
	}
	if displayName != "" && rec.DisplayName != displayName {
		rec.DisplayName = displayName
		s.saveSocialStateLocked()
	}
	return rec
}

func (s *Store) FindAccountByIDLocked(accountID string) *AccountRecord {
	if s.Accounts == nil {
		return nil
	}
	if rec, ok := s.Accounts[accountID]; ok {
		return rec
	}
	needle := strings.ToLower(strings.TrimSpace(accountID))
	for k, rec := range s.Accounts {
		if strings.ToLower(k) == needle {
			return rec
		}
	}
	return nil
}

func (s *Store) FindAccountByPUIDLocked(puid string) *AccountRecord {
	for _, rec := range s.Accounts {
		if rec.ProductUserID == puid {
			return rec
		}
	}
	return nil
}

func (s *Store) FindAccountsByDisplayNameLocked(name string) []*AccountRecord {
	needle := strings.ToLower(strings.TrimSpace(name))
	if needle == "" {
		return nil
	}
	var out []*AccountRecord
	for _, rec := range s.Accounts {
		if strings.ToLower(rec.DisplayName) == needle || strings.ToLower(rec.AccountID) == needle {
			out = append(out, rec)
		}
	}
	return out
}

func (s *Store) ensureFriendStateLocked(accountID string) *FriendState {
	if s.Friends == nil {
		s.Friends = make(map[string]*FriendState)
	}
	fs, ok := s.Friends[accountID]
	if !ok {
		fs = newFriendState()
		s.Friends[accountID] = fs
	}
	return fs
}

func (s *Store) AddOrAcceptFriend(fromID, toID string) string {
	fromID = strings.TrimSpace(fromID)
	toID = strings.TrimSpace(toID)
	if fromID == "" || toID == "" || fromID == toID {
		return "invalid"
	}

	s.Mu.Lock()
	defer s.Mu.Unlock()

	fromFS := s.ensureFriendStateLocked(fromID)
	toFS := s.ensureFriendStateLocked(toID)
	now := time.Now().UTC().Format("2006-01-02T15:04:05.000Z")

	if _, ok := fromFS.Friends[toID]; ok {
		return "friends"
	}
	if _, ok := fromFS.Incoming[toID]; ok {
		delete(fromFS.Incoming, toID)
		delete(toFS.Outgoing, fromID)
		fromFS.Friends[toID] = now
		toFS.Friends[fromID] = now
		s.saveSocialStateLocked()
		return "accepted"
	}
	fromFS.Outgoing[toID] = now
	toFS.Incoming[fromID] = now
	s.saveSocialStateLocked()
	return "pending"
}

func (s *Store) RemoveFriend(fromID, toID string) string {
	fromID = strings.TrimSpace(fromID)
	toID = strings.TrimSpace(toID)
	if fromID == "" || toID == "" {
		return ""
	}

	s.Mu.Lock()
	defer s.Mu.Unlock()

	kind := ""
	if fs, ok := s.Friends[fromID]; ok {
		if _, wasFriend := fs.Friends[toID]; wasFriend {
			kind = "friend"
		} else if _, wasInc := fs.Incoming[toID]; wasInc {
			kind = "invite"
		} else if _, wasOut := fs.Outgoing[toID]; wasOut {
			kind = "invite"
		}
		delete(fs.Friends, toID)
		delete(fs.Incoming, toID)
		delete(fs.Outgoing, toID)
	}
	if fs, ok := s.Friends[toID]; ok {
		if kind == "" {
			if _, wasFriend := fs.Friends[fromID]; wasFriend {
				kind = "friend"
			} else if _, wasInc := fs.Incoming[fromID]; wasInc {
				kind = "invite"
			} else if _, wasOut := fs.Outgoing[fromID]; wasOut {
				kind = "invite"
			}
		}
		delete(fs.Friends, fromID)
		delete(fs.Incoming, fromID)
		delete(fs.Outgoing, fromID)
	}
	s.saveSocialStateLocked()
	return kind
}

func (s *Store) GetFriendSummary(accountID string) map[string]any {
	s.Mu.RLock()
	defer s.Mu.RUnlock()

	fs := s.Friends[accountID]

	friends := make([]map[string]any, 0)
	incoming := make([]map[string]any, 0)
	outgoing := make([]map[string]any, 0)

	if fs != nil {
		friendIDs := sortedKeys(fs.Friends)
		for _, id := range friendIDs {
			friends = append(friends, map[string]any{
				"accountId": id,
				"groups":    []any{},
				"mutual":    0,
				"alias":     "",
				"note":      "",
				"favorite":  false,
				"created":   fs.Friends[id],
			})
		}
		incomingIDs := sortedKeys(fs.Incoming)
		for _, id := range incomingIDs {
			incoming = append(incoming, map[string]any{
				"accountId": id,
				"mutual":    0,
				"favorite":  false,
				"created":   fs.Incoming[id],
			})
		}
		outgoingIDs := sortedKeys(fs.Outgoing)
		for _, id := range outgoingIDs {
			outgoing = append(outgoing, map[string]any{
				"accountId": id,
				"mutual":    0,
				"favorite":  false,
				"created":   fs.Outgoing[id],
			})
		}
	}

	return map[string]any{
		"friends":  friends,
		"incoming": incoming,
		"outgoing": outgoing,
		"settings": map[string]any{
			"privacy": map[string]any{
				"receiveInvites": "ALL",
			},
		},
		"blockList": []any{},
	}
}

func sortedKeys(m map[string]string) []string {
	keys := make([]string, 0, len(m))
	for k := range m {
		keys = append(keys, k)
	}
	sort.Strings(keys)
	return keys
}
