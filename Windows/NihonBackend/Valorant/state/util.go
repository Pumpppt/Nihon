package state

import (
	"bytes"
	"encoding/base64"
	"encoding/json"
	"strings"

	"nihon/backend/Valorant/responses"
)

func decodeBase64(s string) ([]byte, error) {
	return base64.RawStdEncoding.DecodeString(strings.TrimRight(s, "="))
}

func sameJSON(a, b any) bool {
	x, _ := json.Marshal(a)
	y, _ := json.Marshal(b)
	return bytes.Equal(x, y)
}

type EndpointDef struct {
	Method      string
	Path        string
	Service     string
	Description string
}

func EndpointsCatalog() []EndpointDef {
	var out []EndpointDef
	_ = json.Unmarshal(responses.Load("tables/endpoints.json"), &out)
	return out
}
