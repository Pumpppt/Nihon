package responses

import (
	"encoding/json"
	"net/http"
	"regexp"
	"strconv"
	"strings"

	"nihon/backend/Fortnite/config"
)

type BuildInfo struct {
	Season     int
	Build      string
	CL         string
	LobbyStage string
}

var (
	reRelease = regexp.MustCompile(`Release-([0-9]+)\.([0-9]+)`)
	reCL      = regexp.MustCompile(`CL-([0-9]+)`)
)

func ParseBuildInfo(r *http.Request) BuildInfo {
	info := BuildInfo{
		Season:     config.DefaultSeason,
		Build:      config.DefaultBuild,
		CL:         config.DefaultCL,
		LobbyStage: "season28",
	}
	ua := r.Header.Get("User-Agent")
	if ua == "" {
		return info
	}
	if m := reRelease.FindStringSubmatch(ua); len(m) == 3 {
		if s, err := strconv.Atoi(m[1]); err == nil && s > 0 {
			info.Season = s
			info.Build = m[1] + "." + m[2]
			info.LobbyStage = lobbyStageForSeason(s, info.Build)
		}
	}
	if m := reCL.FindStringSubmatch(ua); len(m) == 2 {
		info.CL = m[1]
	}
	return info
}

func lobbyStageForSeason(season int, build string) string {
	switch {
	case build == "10.40":
		return "seasonx"
	case season == 2:
		return "winter19"
	case season == 10:
		return "seasonx"
	case season == 12:
		return "season12"
	case season == 14:
		return "season14"
	case season == 17:
		return "season17"
	case season == 20:
		return "season20"
	case season == 23:
		return "season23"
	case season == 26:
		return "season26"
	case season == 27:
		return "season27"
	case season == 28:
		return "season28"
	case season >= 29:
		return "season" + strconv.Itoa(season)
	default:
		return "season" + strconv.Itoa(season)
	}
}

func WriteJSON(w http.ResponseWriter, status int, payload any) {
	w.Header().Set("Content-Type", "application/json")
	w.WriteHeader(status)
	_ = json.NewEncoder(w).Encode(payload)
}

func WriteEpicError(w http.ResponseWriter, status int, code, message, service string, numeric int) {
	w.Header().Set("X-Epic-Error-Name", code)
	w.Header().Set("X-Epic-Error-Code", strconv.Itoa(numeric))
	WriteJSON(w, status, map[string]any{
		"errorCode":          code,
		"errorMessage":       message,
		"messageVars":        []any{},
		"numericErrorCode":   numeric,
		"originatingService": service,
		"intent":             "prod-live",
	})
}

func IsFortniteRequest(r *http.Request) bool {
	if strings.EqualFold(r.Header.Get("X-Nihon-Game"), "fortnite") {
		return true
	}
	ua := strings.ToLower(r.Header.Get("User-Agent"))
	if strings.Contains(ua, "fortnite") {
		return true
	}
	q := r.URL.Query()
	for _, key := range []string{"deployment_id", "deploymentId", "client_id", "clientId", "sandbox_id", "product_id"} {
		v := strings.ToLower(q.Get(key))
		if v == config.DefaultDeploymentID || v == config.DefaultClientID || v == "fn" || v == "prod-fn" {
			return true
		}
	}
	return false
}
