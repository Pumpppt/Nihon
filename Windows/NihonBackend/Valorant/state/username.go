package state

import (
	"crypto/sha1"
	"fmt"
	"strings"
)

// NameID is the stable PUUID of a username: same name, same account.
func NameID(name string) string {
	b := sha1.Sum([]byte("nihon:" + strings.ToLower(name)))
	b[6], b[8] = b[6]&0x0f|0x50, b[8]&0x3f|0x80
	return fmt.Sprintf("%x-%x-%x-%x-%x", b[0:4], b[4:6], b[6:8], b[8:10], b[10:16])
}

// Login returns the account of a username sent by the game ("name" or
// "name#tag"), creating it the first time.
func (s *State) Login(username string) Account {
	name, tag, _ := strings.Cut(strings.TrimSpace(username), "#")
	s.mu.Lock()
	for _, a := range s.profiles {
		if strings.EqualFold(a.GameName, name) && (tag == "" || strings.EqualFold(a.TagLine, tag)) {
			defer s.mu.Unlock()
			return clone(a)
		}
	}
	s.mu.Unlock()
	return s.Rename(NameID(name), name, tag)
}
