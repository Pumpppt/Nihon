package routes

import (
	"net/http"
	"strings"

	"nihon/backend/Fortnite/profile"
	"nihon/backend/Fortnite/responses"
)

func RouteHTTP(s *profile.Store, w http.ResponseWriter, r *http.Request) (catalogKey, category string, handled bool) {
	p := r.URL.Path

	switch {
	// Nihon Fortnite Config API
	case p == "/api/fortnite/config":
		responses.HandleFortniteConfigAPI(s, w, r)
		return r.Method + " /api/fortnite/config", "Fortnite Misc", true

	// Auth Epic v2 & EOS (scoped to Fortnite requests where Rocket League shares the path)
	case p == "/epic/oauth/v2/token" && responses.IsFortniteRequest(r):
		responses.HandleEpicOAuthV2Token(s, w, r)
		return "POST /epic/oauth/v2/token", "Fortnite Auth v2", true
	case p == "/epic/oauth/v2/tokenInfo" && responses.IsFortniteRequest(r):
		responses.HandleEpicOAuthV2TokenInfo(s, w, r)
		return "POST /epic/oauth/v2/tokenInfo", "Fortnite Auth v2", true
	case p == "/epic/oauth/v2/revoke":
		responses.HandleEpicOAuthV2Revoke(s, w, r)
		return "POST /epic/oauth/v2/revoke", "Fortnite Auth v2", true
	case p == "/epic/oauth/v2/exchange" && responses.IsFortniteRequest(r):
		responses.HandleOAuthExchange(s, w, r)
		return "GET /epic/oauth/v2/exchange", "Fortnite Auth v2", true
	case (p == "/epic/id/v2/sdk/accounts" || p == "/epic/id/v1/accounts") && responses.IsFortniteRequest(r):
		responses.HandleEpicSDKAccounts(s, w, r)
		return "GET /epic/id/v2/sdk/accounts", "Fortnite Auth v2", true
	case p == "/auth/v1/oauth/token" && responses.IsFortniteRequest(r):
		responses.HandleEOSConnectToken(s, w, r)
		return "POST /auth/v1/oauth/token", "Fortnite Auth v2", true
	case p == "/auth/v1/turn/credentials":
		responses.HandleTurnCredentials(w, r)
		return "POST /auth/v1/turn/credentials", "Fortnite Auth v2", true
	case p == "/publickey/v2/publickey" && responses.IsFortniteRequest(r):
		responses.WriteJSON(w, http.StatusOK, map[string]any{"key": profile.RandomHex(32)})
		return "POST /publickey/v2/publickey", "Fortnite Auth v2", true
	case (p == "/sdk/v1/default" || strings.HasPrefix(p, "/sdk/v1/product/")) && responses.IsFortniteRequest(r):
		responses.HandleFortniteSDKConfig(s, w, r)
		return "GET /sdk/v1/default", "Fortnite Auth v2", true
	case strings.HasPrefix(p, "/v1/epic-settings/public/users/") && responses.IsFortniteRequest(r):
		responses.HandleEpicSettings(w, r)
		return r.Method + " /v1/epic-settings/public/users/{accountId}/values", "Fortnite Auth v2", true
	case strings.HasPrefix(p, "/epic/socs/v1/users/"):
		responses.HandleSOCSSettings(w, r)
		return "POST /epic/socs/v1/users/{accountId}/settings/query", "Fortnite Auth v2", true
	case strings.HasPrefix(p, "/epic/chat/v1/public/"):
		responses.HandleEpicChat(w, r)
		return "GET /epic/chat/v1/public/_/users/{accountId}/summary", "Fortnite Social", true
	case strings.HasPrefix(p, "/epic/party/internal/v2/users/"):
		responses.HandleEOSPartyV2(s, w, r)
		return "GET /epic/party/internal/v2/users/{accountId}", "Fortnite Party", true

	// Classic Account OAuth, Public Account, Persona & Search
	case p == "/account/api/oauth/token":
		responses.HandleAccountOAuthToken(s, w, r)
		return "POST /account/api/oauth/token", "Fortnite Auth", true
	case p == "/account/api/oauth/verify":
		responses.HandleAccountOAuthVerify(s, w, r)
		return "GET /account/api/oauth/verify", "Fortnite Auth", true
	case p == "/account/api/oauth/exchange":
		responses.HandleOAuthExchange(s, w, r)
		return r.Method + " /account/api/oauth/exchange", "Fortnite Auth", true
	case strings.HasPrefix(p, "/account/api/oauth/sessions/"):
		responses.HandleKillSessions(s, w, r)
		return "DELETE /account/api/oauth/sessions/kill", "Fortnite Auth", true
	case p == "/account/api/oauth/deviceAuthorization":
		responses.WriteJSON(w, http.StatusOK, map[string]any{
			"user_code":        "NIHONFN",
			"device_code":      profile.RandomHex(16),
			"verification_uri": "http://" + s.BoundAddr() + "/dashboard",
			"expires_in":       600,
			"interval":         5,
		})
		return "POST /account/api/oauth/deviceAuthorization", "Fortnite Auth", true
	case strings.HasPrefix(p, "/account/api/public/account"):
		responses.HandlePublicAccount(s, w, r)
		return "GET /account/api/public/account/{accountId}", "Fortnite Auth", true
	case p == "/account/api/epicdomains/ssodomains":
		responses.WriteJSON(w, http.StatusOK, []string{"unrealengine.com", "unrealtournament.com", "fortnite.com", "epicgames.com"})
		return "GET /account/api/epicdomains/ssodomains", "Fortnite Auth", true
	case strings.HasPrefix(p, "/account/api/"):
		responses.WriteJSON(w, http.StatusOK, map[string]any{})
		return r.Method + " " + p, "Fortnite Auth", true
	case p == "/persona/api/public/account/lookup", p == "/api/v1/public/accounts", strings.HasPrefix(p, "/api/v1/search/"):
		responses.HandlePersonaAndSearch(s, w, r)
		return r.Method + " " + p, "Fortnite Auth", true

	// Lightswitch, WaitingRoom, VersionCheck, Version, EULA, Content Controls
	case strings.HasPrefix(p, "/lightswitch/api/service/"):
		responses.HandleLightswitchStatus(w, r)
		return "GET /lightswitch/api/service/bulk/status", "Fortnite Status", true
	case p == "/waitingroom/api/waitingroom":
		responses.HandleWaitingRoom(w, r)
		return "GET /waitingroom/api/waitingroom", "Fortnite Status", true
	case p == "/fortnite/api/version":
		responses.HandleFortniteVersion(w, r)
		return "GET /fortnite/api/version", "Fortnite Status", true
	case strings.HasPrefix(p, "/fortnite/api/v2/versioncheck"), strings.HasPrefix(p, "/fortnite/api/versioncheck"):
		responses.HandleVersionCheck(w, r)
		return "GET /fortnite/api/v2/versioncheck/{platform}", "Fortnite Status", true
	case strings.HasPrefix(p, "/eulatracking/api/public/"), strings.HasPrefix(p, "/eulatracking/api/shared/"):
		responses.HandleEula(w, r)
		return "GET /eulatracking/api/public/agreements/fn", "Fortnite Status", true
	case strings.HasPrefix(p, "/content-controls/"):
		responses.HandleContentControls(w, r)
		return r.Method + " /content-controls/{accountId}", "Fortnite Status", true

	// MCP & Locker (v3 + v4) & Quests v3 & Magpie & Relics & LEGO Worlds
	case strings.HasPrefix(p, "/fortnite/api/game/v2/profile/"):
		responses.HandleMCP(s, w, r)
		return "POST /fortnite/api/game/v2/profile/{accountId}/client/{op}", "Fortnite MCP", true
	case strings.HasPrefix(p, "/api/locker/v3/"), strings.HasPrefix(p, "/api/locker/v4/"), strings.HasPrefix(p, "/api/v1/locker/v4/"):
		responses.HandleLockerV4(s, w, r)
		return r.Method + " /api/locker/v4/{dep}/account/{accountId}", "Fortnite Locker", true
	case strings.HasPrefix(p, "/api/quest/v3/"):
		responses.HandleQuestV3(s, w, r)
		return "GET /api/quest/v3/{dep}/progress/account/{accountId}", "Fortnite MCP", true
	case strings.HasPrefix(p, "/api/v1/namespace/fn/worlds/"):
		responses.HandleLegoWorlds(s, w, r)
		return r.Method + " /api/v1/namespace/fn/worlds/...", "Fortnite MCP", true
	case strings.HasPrefix(p, "/api/magpie/v2/"):
		responses.HandleMagpieInventory(w, r)
		return "GET /api/magpie/v2/deployment/{dep}/.../inventory", "Fortnite MCP", true
	case strings.HasPrefix(p, "/fortnite/api/game/v2/extractablerelics/"):
		responses.HandleExtractableRelics(w, r)
		return r.Method + " /fortnite/api/game/v2/extractablerelics/...", "Fortnite MCP", true
	case strings.HasPrefix(p, "/fortnite/api/game/v2/br-inventory/account/"):
		responses.HandleBRInventory(s, w, r)
		return "GET /fortnite/api/game/v2/br-inventory/account/{accountId}", "Fortnite MCP", true
	case strings.HasPrefix(p, "/fortnite/api/game/v2/privacy/account/"):
		responses.HandlePrivacySettings(w, r)
		return r.Method + " /fortnite/api/game/v2/privacy/account/{accountId}", "Fortnite MCP", true
	case p == "/fortnite/api/game/v2/enabled_features":
		responses.WriteJSON(w, http.StatusOK, []any{})
		return "GET /fortnite/api/game/v2/enabled_features", "Fortnite MCP", true
	case p == "/fortnite/api/game/v2/world/info":
		responses.WriteJSON(w, http.StatusOK, map[string]any{
			"theaters":      []any{},
			"missions":      []any{},
			"missionAlerts": []any{},
		})
		return "GET /fortnite/api/game/v2/world/info", "Fortnite MCP", true
	case p == "/fortnite/api/game/v2/homebase/allowed-name-chars":
		responses.HandleAllowedNameChars(w, r)
		return "GET /fortnite/api/game/v2/homebase/allowed-name-chars", "Fortnite MCP", true
	case strings.HasPrefix(p, "/fortnite/api/game/v2/friendcodes/"):
		responses.WriteJSON(w, http.StatusOK, []any{})
		return "GET /fortnite/api/game/v2/friendcodes/{accountId}/epic", "Fortnite MCP", true
	case strings.HasPrefix(p, "/fortnite/api/game/v2/chat/"):
		responses.HandleFortniteChat(w, r)
		return "POST /fortnite/api/game/v2/chat/...", "Fortnite Social", true
	case strings.HasPrefix(p, "/fortnite/api/game/v2/grant_access/"),
		strings.HasPrefix(p, "/fortnite/api/game/v2/twitch/"),
		strings.HasPrefix(p, "/fortnite/api/game/v2/profileToken/verify/"),
		strings.HasPrefix(p, "/fortnite/api/feedback/"):
		w.WriteHeader(http.StatusNoContent)
		return r.Method + " " + p, "Fortnite MCP", true
	case strings.HasPrefix(p, "/fortnite/api/game/v2/tryPlayOnPlatform/account/"):
		w.Header().Set("Content-Type", "text/plain")
		w.WriteHeader(http.StatusOK)
		_, _ = w.Write([]byte("true"))
		return "POST /fortnite/api/game/v2/tryPlayOnPlatform/account/{accountId}", "Fortnite MCP", true
	case strings.HasPrefix(p, "/fortnite/api/receipts/v1/account/"):
		responses.WriteJSON(w, http.StatusOK, []any{})
		return "GET /fortnite/api/receipts/v1/account/{accountId}/receipts", "Fortnite MCP", true

	// MME (Matchmaking Engine) + EOS Matchmaking v2 + Verify Match
	case strings.HasPrefix(p, "/fortnite/api/game/v2/matchmakingservice/ticket/player/"):
		responses.HandleMatchmakingTicket(s, w, r)
		return "GET /fortnite/api/game/v2/matchmakingservice/ticket/player/{accountId}", "Fortnite MME", true
	case strings.HasPrefix(p, "/fortnite/api/game/v2/matchmakingservice/ticket/session/"):
		responses.WriteJSON(w, http.StatusOK, map[string]any{
			"serviceUrl": "ws://" + s.BoundAddr() + "/ws/fortnite/matchmaker",
			"ticketType": "mms-session",
			"payload":    profile.RandomHex(24),
			"signature":  profile.RandomHex(32),
		})
		return "GET /fortnite/api/game/v2/matchmakingservice/ticket/session/{sessionId}", "Fortnite MME", true
	case strings.HasPrefix(p, "/fortnite/api/game/v2/matchmaking/account/"):
		responses.HandleMatchmakingAccountSession(s, w, r)
		return "GET /fortnite/api/game/v2/matchmaking/account/{accountId}/session/{sessionId}", "Fortnite MME", true
	case strings.HasPrefix(p, "/fortnite/api/matchmaking/session"):
		responses.HandleMatchmakingSession(s, w, r)
		return r.Method + " /fortnite/api/matchmaking/session/{sessionId}", "Fortnite MME", true
	case strings.HasPrefix(p, "/epic/matchmaking/v2/"), p == "/api/verify/match":
		responses.HandleEOSMatchmakingV2(w, r)
		return r.Method + " " + p, "Fortnite MME", true

	// Discovery & Links/Mnemonics
	case strings.HasPrefix(p, "/fortnite/api/discovery/accessToken/"):
		responses.HandleDiscoveryAccessToken(s, w, r)
		return r.Method + " /fortnite/api/discovery/accessToken/{branch}", "Fortnite Discovery", true
	case strings.HasPrefix(p, "/api/v2/discovery/surface/") && strings.HasSuffix(p, "/page"):
		responses.HandleDiscoveryExtra(s, w, r)
		return "POST /api/v2/discovery/surface/{surface}/page", "Fortnite Discovery", true
	case p == "/api/v2/discovery/link-entries":
		responses.HandleDiscoveryExtra(s, w, r)
		return "POST /api/v2/discovery/link-entries", "Fortnite Discovery", true
	case strings.HasPrefix(p, "/api/v1/discovery/surface/"), strings.HasPrefix(p, "/fortnite/api/game/v2/creative/discovery/surface/"):
		responses.HandleDiscoverySurfaceV1(s, w, r)
		return "POST /api/v1/discovery/surface/{accountId}", "Fortnite Discovery", true
	case strings.HasPrefix(p, "/api/v2/discovery/surface/"), strings.Contains(p, "/api/v2/discovery/surface/"):
		responses.HandleDiscoverySurfaceV2(s, w, r)
		return "POST /api/v2/discovery/surface/{surfaceName}", "Fortnite Discovery", true
	case strings.HasPrefix(p, "/links/api/fn/mnemonic"):
		responses.HandleLinksMnemonic(s, w, r)
		return r.Method + " /links/api/fn/mnemonic", "Fortnite Discovery", true
	case strings.HasPrefix(p, "/api/v1/links/"):
		responses.HandleLinksUser(s, w, r)
		return r.Method + " /api/v1/links/{endpoint}", "Fortnite Discovery", true
	case strings.HasPrefix(p, "/fortnite/api/game/v2/creative/favorites/"), strings.HasPrefix(p, "/fortnite/api/game/v2/creative/history/"):
		responses.HandleLinksUser(s, w, r)
		return "GET /fortnite/api/game/v2/creative/favorites/{accountId}", "Fortnite Discovery", true
	case strings.HasPrefix(p, "/fortnite/api/game/v2/creative/"):
		responses.WriteJSON(w, http.StatusOK, map[string]any{"results": []any{}, "hasMore": false})
		return "GET /fortnite/api/game/v2/creative/...", "Fortnite Discovery", true
	case p == "/api/v1/search":
		responses.WriteJSON(w, http.StatusOK, []any{})
		return "POST /api/v1/search", "Fortnite Discovery", true

	// News, Content Pages, MOTD, Calendar, Storefront, Cloudstorage, Launcher/Builds
	case p == "/content/api/pages/fortnite-game/spark-tracks",
		p == "/content/api/pages/fortnite-game/radio-stations",
		p == "/content/api/pages/fortnite-game/seasonpasses",
		p == "/content/api/pages/fortnite-game/eventscreens":
		responses.HandleContentSubPage(w, r)
		return "GET " + p, "Fortnite News", true
	case strings.HasPrefix(p, "/content/api/pages/"):
		responses.HandleContentPages(s, w, r)
		return "GET /content/api/pages/fortnite-game", "Fortnite News", true
	case strings.HasPrefix(p, "/api/v1/fortnite-br/surfaces/"),
		strings.HasPrefix(p, "/api/v1/fortnite-br/channel/motd/"),
		strings.HasPrefix(p, "/content-service/api/v1/fortnite-br/surfaces/motd/"):
		responses.HandleMOTDTarget(s, w, r)
		return "POST /api/v1/fortnite-br/surfaces/motd/target", "Fortnite News", true
	case strings.HasPrefix(p, "/api/v1/fortnite-br/channel/interstitials/"):
		w.WriteHeader(http.StatusNoContent)
		return "POST /api/v1/fortnite-br/channel/interstitials/target", "Fortnite News", true
	case strings.HasPrefix(p, "/api/v1/fortnite-br/interactions"):
		responses.WriteJSON(w, http.StatusOK, map[string]any{"status": "OK"})
		return "POST /api/v1/fortnite-br/interactions", "Fortnite News", true
	case p == "/fortnite/api/calendar/v1/timeline":
		responses.HandleCalendarTimeline(s, w, r)
		return "GET /fortnite/api/calendar/v1/timeline", "Fortnite News", true
	case p == "/fortnite/api/storefront/v2/catalog":
		responses.HandleStorefrontCatalog(s, w, r)
		return "GET /fortnite/api/storefront/v2/catalog", "Fortnite Storefront", true
	case strings.HasPrefix(p, "/fortnite/api/storefront/v2/gift/check_eligibility/"):
		responses.HandleGiftEligibility(w, r)
		return "GET /fortnite/api/storefront/v2/gift/check_eligibility/...", "Fortnite Storefront", true
	case p == "/fortnite/api/storefront/v2/keychain":
		responses.HandleKeychain(w, r)
		return "GET /fortnite/api/storefront/v2/keychain", "Fortnite Storefront", true
	case strings.HasPrefix(p, "/fortnite/api/storeaccess/v1/request_access/"):
		w.WriteHeader(http.StatusNoContent)
		return r.Method + " /fortnite/api/storeaccess/v1/request_access/{accountId}", "Fortnite Storefront", true
	case strings.HasPrefix(p, "/catalog/api/shared/bulk/offers"), strings.HasPrefix(p, "/catalog/api/shared/namespace/fn/bulk/offers"):
		responses.WriteJSON(w, http.StatusOK, map[string]any{})
		return r.Method + " /catalog/api/shared/bulk/offers", "Fortnite Storefront", true
	case strings.HasPrefix(p, "/affiliate/api/public/affiliates/slug/"):
		slug := strings.TrimPrefix(p, "/affiliate/api/public/affiliates/slug/")
		responses.WriteJSON(w, http.StatusOK, map[string]any{
			"id":          profile.DeterministicAccountID(slug),
			"slug":        slug,
			"displayName": slug,
			"status":      "ACTIVE",
			"verified":    true,
		})
		return "GET /affiliate/api/public/affiliates/slug/{slug}", "Fortnite Storefront", true
	case p == "/fortnite/api/cloudstorage/user/config":
		responses.HandleCloudstorageSystem(w, r)
		return "GET /fortnite/api/cloudstorage/user/config", "Fortnite Cloudstorage", true
	case strings.HasPrefix(p, "/fortnite/api/cloudstorage/system"):
		responses.HandleCloudstorageSystem(w, r)
		return "GET /fortnite/api/cloudstorage/system", "Fortnite Cloudstorage", true
	case strings.HasPrefix(p, "/fortnite/api/cloudstorage/user/"):
		responses.HandleCloudstorageUser(s, w, r)
		return r.Method + " /fortnite/api/cloudstorage/user/{accountId}", "Fortnite Cloudstorage", true
	case p == "/launcher/api/public/distributionpoints" || p == "/launcher/api/public/distributionpoints/":
		responses.HandleDistributionPoints(s, w, r)
		return "GET /launcher/api/public/distributionpoints", "Fortnite Launcher", true
	case strings.HasPrefix(p, "/launcher/api/public/assets/"):
		responses.HandleLauncherAssets(s, w, r)
		return "GET /launcher/api/public/assets/{platform}/{catalogItemId}/{appName}", "Fortnite Launcher", true
	case strings.HasPrefix(p, "/Builds/Fortnite/Content/CloudDir/"):
		responses.HandleCloudDir(w, r)
		return "GET /Builds/Fortnite/Content/CloudDir/...", "Fortnite Launcher", true

	// Party, Friends, Presence, SocialBan, Stats, Leaderboards, Events, Profile, Content v2/v4, Misc
	case strings.HasPrefix(p, "/party/api/v1/"):
		responses.HandleParty(s, w, r)
		return r.Method + " /party/api/v1/Fortnite/...", "Fortnite Party", true
	case strings.HasPrefix(p, "/friends/api/"):
		responses.HandleFriends(s, w, r)
		return r.Method + " /friends/api/...", "Fortnite Social", true
	case strings.HasPrefix(p, "/presence/api/"):
		responses.WriteJSON(w, http.StatusOK, map[string]any{})
		return r.Method + " /presence/api/...", "Fortnite Social", true
	case strings.HasPrefix(p, "/socialban/api/"):
		responses.WriteJSON(w, http.StatusOK, map[string]any{"bans": []any{}, "warnings": []any{}})
		return "GET /socialban/api/public/v1/{accountId}", "Fortnite Social", true
	case strings.HasPrefix(p, "/fortnite/api/statsv2/"),
		strings.HasPrefix(p, "/statsproxy/api/statsv2/"),
		strings.HasPrefix(p, "/fortnite/api/stats/accountId/"):
		responses.HandleStatsV2(s, w, r)
		return r.Method + " /fortnite/api/statsv2/...", "Fortnite Stats", true
	case strings.HasPrefix(p, "/api/v1/events/Fortnite/"),
		strings.HasPrefix(p, "/fortnite/api/game/v2/events/"):
		responses.HandleEvents(s, w, r)
		return r.Method + " /api/v1/events/Fortnite/...", "Fortnite Stats", true
	case p == "/api/v1/players/Fortnite/tokens":
		responses.HandlePlayerTokens(s, w, r)
		return "GET /api/v1/players/Fortnite/tokens", "Fortnite Stats", true
	case strings.HasPrefix(p, "/api/v1/leaderboards/Fortnite/"),
		strings.HasPrefix(p, "/fortnite/api/game/v2/leaderboards/"),
		strings.HasPrefix(p, "/fortnite/api/leaderboards/type/"):
		responses.HandleLeaderboards(s, w, r)
		return r.Method + " /api/v1/leaderboards/Fortnite/...", "Fortnite Stats", true
	case strings.HasPrefix(p, "/api/v2/interactions/"):
		w.WriteHeader(http.StatusNoContent)
		return "GET /api/v2/interactions/...", "Fortnite Social", true
	case strings.HasPrefix(p, "/api/v1/lfg/Fortnite/"):
		responses.HandleLFGSettings(w, r)
		return "GET /api/v1/lfg/Fortnite/users/{accountId}/settings", "Fortnite Social", true
	case strings.HasPrefix(p, "/followers/api/v1/FortniteLive/"):
		responses.WriteJSON(w, http.StatusOK, map[string]any{"followers": []any{}, "following": []any{}})
		return "GET /followers/api/v1/FortniteLive/{accountId}/...", "Fortnite Social", true
	case strings.HasPrefix(p, "/api/content/v2/launch-data"), strings.HasPrefix(p, "/api/content/v4/launch-data"):
		w.WriteHeader(http.StatusNoContent)
		return "GET " + p, "Fortnite Misc", true
	case strings.HasPrefix(p, "/api/content/v2/link/"), strings.HasPrefix(p, "/api/content/v4/link/"), strings.HasPrefix(p, "/api/content/v4/cooked-content-package/"):
		responses.HandleCookedContentPackage(w, r)
		return "GET /api/content/v4/link/{linkId}/cooked-content-package", "Fortnite Misc", true
	case strings.HasPrefix(p, "/api/v1/games/fortnite/tracks/"),
		strings.HasPrefix(p, "/api/v1/games/fortnite/trackprogress/"),
		p == "/api/community/v1/fn-client/community-highlights":
		w.WriteHeader(http.StatusNoContent)
		return "GET " + p, "Fortnite Misc", true
	case p == "/profile/play_region", p == "/profile/privacy_settings", p == "/profile/languages":
		responses.WriteJSON(w, http.StatusOK, map[string]any{"status": "OK"})
		return r.Method + " " + p, "Fortnite Misc", true
	case p == "/region/check":
		responses.HandleRegionCheck(w, r)
		return "POST /region/check", "Fortnite Misc", true
	case p == "/region":
		responses.WriteJSON(w, http.StatusOK, map[string]any{
			"continent":    map[string]any{"code": "EU", "geoname_id": 6255148, "names": map[string]string{"en": "Europe"}},
			"country":      map[string]any{"iso_code": "GB", "geoname_id": 2635167, "names": map[string]string{"en": "United Kingdom"}},
			"subdivisions": []any{},
		})
		return "GET /region", "Fortnite Misc", true
	case strings.HasPrefix(p, "/hotconfigs/v2/"):
		responses.WriteJSON(w, http.StatusOK, map[string]any{})
		return "GET /hotconfigs/v2/livefn.json", "Fortnite Misc", true
	case p == "/api/v1/user/setting":
		responses.WriteJSON(w, http.StatusOK, []any{})
		return "POST /api/v1/user/setting", "Fortnite Misc", true
	case strings.HasPrefix(p, "/api/v1/assets/Fortnite/"):
		responses.WriteJSON(w, http.StatusOK, map[string]any{"FortCreativeDiscoverySurface": map[string]any{"meta": map[string]any{"promotion": 1}, "assets": map[string]any{}}})
		return "POST /api/v1/assets/Fortnite/{branch}/{cl}", "Fortnite Misc", true
	case p == "/api/v1/installation/login":
		w.WriteHeader(http.StatusNoContent)
		return "POST /api/v1/installation/login", "Fortnite Misc", true
	case p == "/api/v1/installation/installations",
		p == "/api/v1/installation/operations",
		p == "/app_installation/status",
		strings.HasPrefix(p, "/mesh/Fortnite/"),
		strings.HasPrefix(p, "/salesEvent/"),
		strings.HasPrefix(p, "/gameRating/"):
		responses.HandleMiscFortniteEndpoints(w, r)
		return r.Method + " " + p, "Fortnite Misc", true
	case strings.HasPrefix(p, "/fortnite/api/game/v2/voice/"):
		responses.WriteJSON(w, http.StatusOK, map[string]any{"token": profile.RandomHex(24)})
		return "POST /fortnite/api/game/v2/voice/{accountId}", "Fortnite Social", true
	case strings.HasPrefix(p, "/fortnite/api/"):
		responses.WriteJSON(w, http.StatusOK, map[string]any{})
		return r.Method + " " + p, "Fortnite Misc", true

	default:
		return "", "", false
	}
}
