package routes

import (
	"net/http"
	"strings"
	"time"

	"nihon/backend/RocketLeague/profile"
	"nihon/backend/RocketLeague/responses"
)

func RouteHTTP(s *profile.Store, w http.ResponseWriter, r *http.Request) (catalogKey, category string, handled bool) {
	p := r.URL.Path
	dispatch := func(svc string, body []byte) map[string]any {
		return DispatchPsyNetRPC(s, svc, body)
	}

	switch {
	case p == "/health":
		responses.WriteJSON(w, http.StatusOK, map[string]any{
			"status": "ok",
			"uptime": time.Since(s.StartedAt).Seconds(),
		})
		return "GET /health", "Dashboard", true

	case p == "/sdk/v1/default":
		responses.HandleSDKConfig(s, w, r)
		return "GET /sdk/v1/default", "EOS SDK", true
	case strings.HasPrefix(p, "/sdk/v1/product/"):
		responses.HandleSDKConfig(s, w, r)
		return "GET /sdk/v1/product/{productId}", "EOS SDK", true

	case p == "/auth/v1/oauth/token":
		responses.HandleEOSConnectToken(s, w, r)
		return "POST /auth/v1/oauth/token", "EOS Auth", true
	case p == "/epic/oauth/v2/token":
		responses.HandleEpicOAuthToken(s, w, r)
		return "POST /epic/oauth/v2/token", "EOS Auth", true
	case p == "/epic/oauth/v2/exchange":
		responses.HandleEpicOAuthExchange(s, w, r)
		return "GET /epic/oauth/v2/exchange", "EOS Auth", true
	case p == "/epic/oauth/v2/tokenInfo":
		responses.HandleEpicTokenInfo(s, w, r)
		return "GET /epic/oauth/v2/tokenInfo", "EOS Auth", true
	case p == "/epic/id/v2/sdk/accounts":
		responses.HandleEpicAccounts(s, w, r)
		return "GET /epic/id/v2/sdk/accounts", "EOS Auth", true
	case p == "/epic/id/v1/accounts":
		responses.HandleEpicAccounts(s, w, r)
		return "GET /epic/id/v1/accounts", "EOS Auth", true
	case p == "/epic/id/v2/clientEula":
		responses.HandleClientEula(s, w, r)
		return "GET /epic/id/v2/clientEula", "EOS Auth", true
	case p == "/user/v9/product-users/search":
		responses.HandleProductUsersSearch(s, w, r)
		return "POST /user/v9/product-users/search", "EOS Auth", true
	case p == "/user/v9/product-users/external-accounts":
		responses.HandleExternalAccounts(s, w, r)
		return "GET /user/v9/product-users/external-accounts", "EOS Auth", true
	case strings.HasPrefix(p, "/publickey/v2/eas"):
		responses.HandlePublicKey(s, w, r)
		return "POST /publickey/v2/eas/", "EOS Auth", true
	case strings.HasPrefix(p, "/publickey/v2"):
		responses.HandlePublicKey(s, w, r)
		return "POST /publickey/v2/", "EOS Auth", true

	case strings.HasPrefix(p, "/epic/friends/v1/"):
		responses.HandleFriends(s, w, r)
		if strings.HasSuffix(p, "/blocklist") {
			return "GET /epic/friends/v1/{accountId}/blocklist", "EOS Social", true
		}
		return "GET /epic/friends/v1/{accountId}", "EOS Social", true
	case strings.HasPrefix(p, "/epic/presence/v1/"):
		responses.HandlePresence(s, w, r)
		return "PATCH /epic/presence/v1/{dep}/{accountId}/presence/{conn}", "EOS Social", true

	case strings.HasPrefix(p, "/datastorage/v2/access/deployment/"):
		responses.HandleDataStorageAccess(s, w, r)
		return "GET /datastorage/v2/access/deployment/{dep}/private/{puid}/", "EOS Storage", true
	case strings.HasPrefix(p, "/storage/"):
		responses.HandleStorageBlob(s, w, r)
		return r.Method + " /storage/{dep}/private/{puid}/{file}", "EOS Storage", true

	case strings.HasPrefix(p, "/stats/v2/"):
		responses.HandleStats(s, w, r)
		return "GET /stats/v2/{dep}/definitions/achievements", "EOS Stats", true
	case strings.HasPrefix(p, "/stats/v1/"):
		responses.HandleStats(s, w, r)
		if strings.HasSuffix(p, "/unlock") {
			return "POST /stats/v1/{dep}/achievements/{puid}/unlock", "EOS Stats", true
		}
		return "GET /stats/v1/{dep}/achievements/{puid}", "EOS Stats", true

	case strings.HasPrefix(p, "/epic/ecom/v3/"):
		responses.HandleEcomOffers(s, w, r)
		return "GET /epic/ecom/v3/identities/{accountId}/namespaces/{ns}/offers", "EOS Store", true

	case strings.HasPrefix(p, "/v1/epic-settings/"):
		responses.HandleKWSSettings(s, w, r)
		return "GET /v1/epic-settings/public/users/{accountId}/values", "Legal & KWS", true
	case strings.HasPrefix(p, "/eulatracking/"):
		responses.HandleEulaTracking(s, w, r)
		return "GET /eulatracking/api/eos/v1/agreements/{key}", "Legal & KWS", true

	case strings.HasPrefix(p, "/v2/Config/BattleCars/"):
		responses.HandlePsyNetConfig(s, w, r)
		return "GET /v2/Config/BattleCars/{build}/{env}/{platform}/{lang}/", "PsyNet", true
	case p == "/rpc/Auth/AuthPlayer/v2":
		responses.HandlePsyNetAuthPlayer(s, w, r)
		return "POST /rpc/Auth/AuthPlayer/v2", "PsyNet", true
	case strings.HasPrefix(p, "/rpc/"):
		responses.HandlePsyNetGenericRPC(dispatch, w, r)
		return r.Method + " " + p, "PsyNet", true

	case strings.HasPrefix(p, "/telemetry/data/api/v1/public/data/clients"):
		responses.HandleTelemetry(s, w, r)
		return "POST /telemetry/data/api/v1/public/data/clients", "Telemetry", true
	case strings.HasPrefix(p, "/telemetry/"), strings.HasPrefix(p, "/datarouter/"):
		responses.HandleTelemetry(s, w, r)
		return "POST /telemetry/data/datarouter/api/v1/public/data", "Telemetry", true

	case strings.HasPrefix(p, "/SpecialEvent/"),
		strings.HasPrefix(p, "/LogoImages/"),
		strings.HasPrefix(p, "/Ads/"),
		strings.HasPrefix(p, "/Legal/"),
		strings.HasPrefix(p, "/EsportsIcons/"),
		strings.HasPrefix(p, "/ShopImages/"),
		strings.HasPrefix(p, "/RocketPass/"),
		strings.HasPrefix(p, "/ChallengeBanners/"),
		strings.HasPrefix(p, "/ChallengeIcons/"),
		strings.HasPrefix(p, "/Playlists/"),
		strings.HasPrefix(p, "/prod/"):
		if r.Header.Get("If-None-Match") != "" || r.Header.Get("If-Modified-Since") != "" {
			w.WriteHeader(http.StatusNotModified)
		} else {
			w.WriteHeader(http.StatusNotFound)
		}
		return r.Method + " " + p, "CDN", true

	default:
		return "", "", false
	}
}
