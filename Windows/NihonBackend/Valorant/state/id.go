package state

import (
	"crypto/rand"
	"fmt"
	"regexp"
	"strings"
)

var uuidShape = regexp.MustCompile(`^[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}$`)

// NewID returns a random UUID.
func NewID() string {
	var b [16]byte
	_, _ = rand.Read(b[:])
	b[6], b[8] = b[6]&0x0f|0x40, b[8]&0x3f|0x80
	return fmt.Sprintf("%x-%x-%x-%x-%x", b[0:4], b[4:6], b[6:8], b[8:10], b[10:])
}

func IsID(s string) bool { return uuidShape.MatchString(s) }

// SanitizeID ensures a PUUID is a valid lowercase hex UUID (UE4 FGuid rejects
// non-hex characters such as 'v' in "v264fe90-..."). Invalid IDs are mapped
// deterministically so state, social data, and tokens stay consistent.
func SanitizeID(s string) string {
	s = strings.ToLower(strings.TrimSpace(s))
	if s == "" {
		return ""
	}
	if uuidShape.MatchString(s) {
		return s
	}
	return NameID("uuid:" + s)
}

// PathID returns the first UUID found among the path segments.
func PathID(p string) string {
	for _, seg := range strings.Split(p, "/") {
		if IsID(seg) {
			return seg
		}
	}
	return ""
}

// StripPID turns "id@domain" into a lower-case id.
func StripPID(v string) string {
	v = strings.ToLower(strings.TrimSpace(v))
	id, _, _ := strings.Cut(v, "@")
	return id
}
