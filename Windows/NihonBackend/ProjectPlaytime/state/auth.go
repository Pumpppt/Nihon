package state

import (
	"encoding/binary"
	"encoding/hex"
	"net/http"
	"strconv"
	"strings"
)

type Identity struct {
	SteamID  string
	Username string
}

// ParseRequestIdentity extracts the live SteamID and Username embedded by
// NihonRedirect's emulated ISteamUser::GetAuthSessionTicket in the Authorization header.
func ParseRequestIdentity(r *http.Request) Identity {
	if r == nil {
		return Identity{}
	}

	if id := parseAuthHeader(r.Header.Get("Authorization")); id.SteamID != "" || id.Username != "" {
		return id
	}

	return Identity{
		SteamID:  strings.TrimSpace(r.Header.Get("X-Steam-Id")),
		Username: strings.TrimSpace(r.Header.Get("X-Steam-Username")),
	}
}

func parseAuthHeader(header string) Identity {
	header = strings.TrimSpace(header)
	if header == "" {
		return Identity{}
	}

	token := header
	if idx := strings.LastIndexByte(header, ' '); idx >= 0 {
		token = strings.TrimSpace(header[idx+1:])
	}

	raw, err := hex.DecodeString(token)
	if err != nil || len(raw) < 24 {
		return Identity{}
	}

	steamIDVal := binary.LittleEndian.Uint64(raw[8:16])
	id := Identity{}
	if steamIDVal > 0 {
		id.SteamID = strconv.FormatUint(steamIDVal, 10)
	}

	// Emulated ticket carries: [24..29]="NIHON\0", [30..31]=uint16 nameLen, [32..]=UTF-8 username
	if len(raw) >= 34 && string(raw[24:30]) == "NIHON\x00" {
		nameLen := int(binary.LittleEndian.Uint16(raw[30:32]))
		if nameLen > 0 && 32+nameLen <= len(raw) {
			id.Username = strings.TrimSpace(string(raw[32 : 32+nameLen]))
		}
	}

	return id
}
