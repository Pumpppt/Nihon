package profile

type EndpointDef struct {
	Method      string `json:"method"`
	Path        string `json:"path"`
	Service     string `json:"service"`
	Description string `json:"description"`
}

func EndpointsCatalog() []EndpointDef {
	return []EndpointDef{
		// Auth Epic v2 & EOS & Account
		{Method: "POST", Path: "/epic/oauth/v2/token", Service: "Auth Epic v2", Description: "Epic Auth v2 OAuth token exchange (authorization_code, exchange_code, refresh_token, client_credentials, password)"},
		{Method: "POST", Path: "/epic/oauth/v2/tokenInfo", Service: "Auth Epic v2", Description: "Inspect active Epic Auth v2 access token"},
		{Method: "POST", Path: "/epic/oauth/v2/revoke", Service: "Auth Epic v2", Description: "Revoke an Epic Auth v2 token"},
		{Method: "GET", Path: "/epic/oauth/v2/exchange", Service: "Auth Epic v2", Description: "Generate Epic Auth v2 exchange code"},
		{Method: "GET", Path: "/epic/id/v2/sdk/accounts", Service: "Auth Epic v2", Description: "Lookup Epic SDK accounts by accountId or displayName"},
		{Method: "POST", Path: "/auth/v1/oauth/token", Service: "Auth Epic v2", Description: "EOS Connect token for Fortnite deployment"},
		{Method: "POST", Path: "/account/api/oauth/token", Service: "Account Auth", Description: "Classic Epic OAuth token issuance"},
		{Method: "GET", Path: "/account/api/oauth/verify", Service: "Account Auth", Description: "Verify active Epic OAuth session"},
		{Method: "GET", Path: "/account/api/oauth/exchange", Service: "Account Auth", Description: "Generate classic OAuth exchange code"},
		{Method: "DELETE", Path: "/account/api/oauth/sessions/kill", Service: "Account Auth", Description: "Kill active OAuth sessions"},
		{Method: "GET", Path: "/account/api/public/account", Service: "Account", Description: "Bulk lookup Fortnite accounts"},
		{Method: "GET", Path: "/account/api/public/account/{accountId}", Service: "Account", Description: "Get Fortnite account details"},
		{Method: "GET", Path: "/account/api/public/account/displayName/{displayName}", Service: "Account", Description: "Find Fortnite account by display name"},
		{Method: "GET", Path: "/account/api/public/account/{accountId}/externalAuths", Service: "Account", Description: "Get linked external auths"},
		{Method: "GET", Path: "/lightswitch/api/service/bulk/status", Service: "Status", Description: "Fortnite Lightswitch service status"},
		{Method: "GET", Path: "/waitingroom/api/waitingroom", Service: "Status", Description: "Fortnite waiting room gate (204 ready)"},
		{Method: "GET", Path: "/fortnite/api/v2/versioncheck/{platform}", Service: "Status", Description: "Client version check (NO_UPDATE)"},
		{Method: "GET", Path: "/eulatracking/api/public/agreements/fn/account/{accountId}", Service: "Status", Description: "Fortnite EULA agreement status"},

		// MCP & Locker
		{Method: "POST", Path: "/fortnite/api/game/v2/profile/{accountId}/client/QueryProfile", Service: "MCP & Locker", Description: "Query athena, common_core, common_public, campaign, creative profiles"},
		{Method: "POST", Path: "/fortnite/api/game/v2/profile/{accountId}/client/ClientQuestLogin", Service: "MCP & Locker", Description: "Login quest sync & profile update"},
		{Method: "POST", Path: "/fortnite/api/game/v2/profile/{accountId}/client/SetCosmeticLockerSlot", Service: "MCP & Locker", Description: "Equip cosmetic item & variants in locker slot"},
		{Method: "POST", Path: "/fortnite/api/game/v2/profile/{accountId}/client/SetCosmeticLockerBanner", Service: "MCP & Locker", Description: "Update locker banner icon and color"},
		{Method: "POST", Path: "/fortnite/api/game/v2/profile/{accountId}/client/SetCosmeticLockerName", Service: "MCP & Locker", Description: "Rename a locker preset"},
		{Method: "POST", Path: "/fortnite/api/game/v2/profile/{accountId}/client/CopyCosmeticLoadout", Service: "MCP & Locker", Description: "Save or load a locker preset"},
		{Method: "POST", Path: "/fortnite/api/game/v2/profile/{accountId}/client/DeleteCosmeticLoadout", Service: "MCP & Locker", Description: "Delete a locker preset"},
		{Method: "POST", Path: "/fortnite/api/game/v2/profile/{accountId}/client/EquipBattleRoyaleCustomization", Service: "MCP & Locker", Description: "Legacy slot equip (skin, backbling, pickaxe, glider, emote, wrap)"},
		{Method: "POST", Path: "/fortnite/api/game/v2/profile/{accountId}/client/SetItemFavoriteStatusBatch", Service: "MCP & Locker", Description: "Favorite or unfavorite locker items"},
		{Method: "POST", Path: "/fortnite/api/game/v2/profile/{accountId}/client/SetItemArchivedStatusBatch", Service: "MCP & Locker", Description: "Archive or unarchive locker items"},
		{Method: "POST", Path: "/fortnite/api/game/v2/profile/{accountId}/client/MarkItemSeen", Service: "MCP & Locker", Description: "Clear new item badge in locker"},
		{Method: "POST", Path: "/fortnite/api/game/v2/profile/{accountId}/client/PurchaseCatalogEntry", Service: "MCP & Locker", Description: "Purchase item from Fortnite Item Shop"},
		{Method: "POST", Path: "/fortnite/api/game/v2/profile/{accountId}/client/SetAffiliateName", Service: "MCP & Locker", Description: "Set Support-a-Creator affiliate code"},
		{Method: "GET", Path: "/api/locker/v3/{deploymentId}/account/{accountId}/items", Service: "MCP & Locker", Description: "Locker v3 items and active loadouts"},
		{Method: "PUT", Path: "/api/locker/v3/{deploymentId}/loadout/{loadoutType}/account/{accountId}/active-loadout", Service: "MCP & Locker", Description: "Locker v3 active loadout update"},
		{Method: "GET", Path: "/api/locker/v4/{deploymentId}/account/{accountId}/items", Service: "MCP & Locker", Description: "Chapter 5/6 Locker v4 items and loadout group"},
		{Method: "PUT", Path: "/api/locker/v4/{deploymentId}/account/{accountId}/active-loadout-group", Service: "MCP & Locker", Description: "Chapter 5/6 Locker v4 active loadout group"},
		{Method: "GET", Path: "/api/locker/v4/{deploymentId}/account/{accountId}/cosmetic-data", Service: "MCP & Locker", Description: "Locker v4 cosmetic metadata"},
		{Method: "GET", Path: "/api/quest/v3/{deploymentId}/progress/account/{accountId}", Service: "MCP & Locker", Description: "Quests v3 progress and account XP"},
		{Method: "GET", Path: "/api/v1/namespace/fn/worlds/accessibleTo/{accountId}", Service: "MCP & Locker", Description: "LEGO Fortnite (Juno) worlds list"},
		{Method: "GET", Path: "/api/magpie/v2/deployment/{deploymentId}/domain/FN1/account/{accountId}/workspace/default/linkMode/live/inventory", Service: "MCP & Locker", Description: "Magpie inventory"},

		// MME (Matchmaking Engine)
		{Method: "GET", Path: "/fortnite/api/game/v2/matchmakingservice/ticket/player/{accountId}", Service: "MME", Description: "Issue MME player matchmaking ticket & WS URL"},
		{Method: "GET", Path: "/ws/fortnite/matchmaker", Service: "MME", Description: "WebSocket Matchmaking Engine (Connecting -> Waiting -> Queued -> SessionAssignment -> Play)"},
		{Method: "GET", Path: "/fortnite/api/game/v2/matchmaking/account/{accountId}/session/{sessionId}", Service: "MME", Description: "Return session encryption key for matched player"},
		{Method: "GET", Path: "/fortnite/api/matchmaking/session/{sessionId}", Service: "MME", Description: "Get live gameserver IP, port, beacon, and session attributes"},
		{Method: "POST", Path: "/fortnite/api/matchmaking/session/{sessionId}/join", Service: "MME", Description: "Confirm player joining matchmaking session"},
		{Method: "POST", Path: "/fortnite/api/matchmaking/session", Service: "MME", Description: "Register a dedicated gameserver session"},
		{Method: "POST", Path: "/fortnite/api/matchmaking/session/matchMakingRequest", Service: "MME", Description: "Query available matchmaking sessions"},
		{Method: "GET", Path: "/fortnite/api/matchmaking/session/findPlayer/{accountId}", Service: "MME", Description: "Find active matchmaking session for player"},
		{Method: "POST", Path: "/epic/matchmaking/v2/{deploymentId}/ticket/join", Service: "MME", Description: "EOS Matchmaking v2 ticket join"},
		{Method: "PUT", Path: "/epic/matchmaking/v2/{deploymentId}/ticket/{ticketId}/heartbeat", Service: "MME", Description: "EOS Matchmaking v2 ticket heartbeat"},
		{Method: "POST", Path: "/api/verify/match", Service: "MME", Description: "Verify match admission"},

		// Discovery
		{Method: "GET", Path: "/fortnite/api/discovery/accessToken/{branch}", Service: "Discovery", Description: "Issue Discovery service access token (GET & POST)"},
		{Method: "POST", Path: "/api/v1/discovery/surface/{accountId}", Service: "Discovery", Description: "Discovery v1 playlist & island surface"},
		{Method: "POST", Path: "/api/v2/discovery/surface/{surfaceName}", Service: "Discovery", Description: "Discovery v2 panels (By Epic, BR, Zero Build, Ranked, Creative)"},
		{Method: "POST", Path: "/api/v2/discovery/surface/{surface}/page", Service: "Discovery", Description: "Discovery v2 panel pagination"},
		{Method: "POST", Path: "/api/v2/discovery/link-entries", Service: "Discovery", Description: "Discovery v2 batch link entries"},
		{Method: "GET", Path: "/links/api/fn/mnemonic/{mnemonic}", Service: "Discovery", Description: "Resolve playlist or island mnemonic metadata"},
		{Method: "POST", Path: "/links/api/fn/mnemonic", Service: "Discovery", Description: "Batch resolve playlist/island mnemonics"},
		{Method: "GET", Path: "/links/api/fn/mnemonic/{mnemonic}/related", Service: "Discovery", Description: "Get related playlists/islands for mnemonic"},
		{Method: "GET", Path: "/api/v1/links/favorites/{accountId}", Service: "Discovery", Description: "Get player favorited discovery islands"},
		{Method: "POST", Path: "/api/v1/links/lock-status/{accountId}/check", Service: "Discovery", Description: "Check playlist lock status"},

		// News, Content, Calendar, Storefront, Cloudstorage, Launcher
		{Method: "GET", Path: "/content/api/pages/fortnite-game", Service: "News & Content", Description: "Fortnite news, MOTD, dynamic lobby background, playlists, emergency notice"},
		{Method: "GET", Path: "/content/api/pages/fortnite-game/spark-tracks", Service: "News & Content", Description: "Festival / Sparks jam tracks"},
		{Method: "GET", Path: "/content/api/pages/fortnite-game/radio-stations", Service: "News & Content", Description: "Vehicle radio stations"},
		{Method: "GET", Path: "/content/api/pages/fortnite-game/seasonpasses", Service: "News & Content", Description: "Season passes content page"},
		{Method: "POST", Path: "/api/v1/fortnite-br/surfaces/motd/target", Service: "News & Content", Description: "Chapter 4/5+ MOTD news feed"},
		{Method: "GET", Path: "/fortnite/api/calendar/v1/timeline", Service: "News & Content", Description: "Season calendar, active events, and shop rotation timeline"},
		{Method: "GET", Path: "/fortnite/api/storefront/v2/catalog", Service: "Storefront", Description: "Fortnite Item Shop catalog"},
		{Method: "GET", Path: "/fortnite/api/storefront/v2/gift/check_eligibility/recipient/{recipientId}/offer/{offerId}", Service: "Storefront", Description: "Check gift eligibility for catalog offer"},
		{Method: "GET", Path: "/fortnite/api/storefront/v2/keychain", Service: "Storefront", Description: "Encrypted pak keychain list"},
		{Method: "GET", Path: "/fortnite/api/cloudstorage/system", Service: "Cloudstorage", Description: "List system hotfix INI files"},
		{Method: "GET", Path: "/fortnite/api/cloudstorage/system/{file}", Service: "Cloudstorage", Description: "Download DefaultEngine.ini / DefaultGame.ini / DefaultRuntimeOptions.ini"},
		{Method: "GET", Path: "/fortnite/api/cloudstorage/user/{accountId}/{file}", Service: "Cloudstorage", Description: "Download/upload player ClientSettings.Sav"},
		{Method: "GET", Path: "/launcher/api/public/distributionpoints", Service: "Launcher & Builds", Description: "Launcher CDN distribution points"},
		{Method: "GET", Path: "/launcher/api/public/assets/{platform}/{catalogItemId}/{appName}", Service: "Launcher & Builds", Description: "Launcher build manifest asset lookup"},
		{Method: "GET", Path: "/content-controls/{accountId}", Service: "Status", Description: "Parental content controls & PIN verification"},

		// Party, Friends, Social, Stats, XMPP
		{Method: "GET", Path: "/party/api/v1/Fortnite/user/{accountId}", Service: "Party & Social", Description: "Get user's active party, invites, and pings"},
		{Method: "POST", Path: "/party/api/v1/Fortnite/parties", Service: "Party & Social", Description: "Create a Fortnite party"},
		{Method: "PATCH", Path: "/party/api/v1/Fortnite/parties/{partyId}", Service: "Party & Social", Description: "Update party metadata/playlist"},
		{Method: "GET", Path: "/epic/party/internal/v2/users/{accountId}", Service: "Party & Social", Description: "EOS Party v2 internal user state"},
		{Method: "GET", Path: "/epic/chat/v1/public/_/users/{accountId}/summary", Service: "Party & Social", Description: "EOS Chat v1 summary & conversations"},
		{Method: "POST", Path: "/epic/socs/v1/users/{accountId}/settings/query", Service: "Party & Social", Description: "EOS SOCS accessibility settings"},
		{Method: "GET", Path: "/friends/api/v1/{accountId}/summary", Service: "Party & Social", Description: "Get friends, incoming/outgoing requests, and blocklist"},
		{Method: "GET", Path: "/persona/api/public/account/lookup", Service: "Party & Social", Description: "Persona account lookup by display name"},
		{Method: "GET", Path: "/ws/fortnite/xmpp", Service: "Party & Social", Description: "XMPP WebSocket service for lobby chat and party pings"},
		{Method: "GET", Path: "/fortnite/api/statsv2/account/{accountId}", Service: "Stats & Events", Description: "Get BR career stats (also /statsproxy/api/statsv2/...)"},
		{Method: "GET", Path: "/api/v1/events/Fortnite/download/{accountId}", Service: "Stats & Events", Description: "Get competitive tournaments and arena/ranked events"},
		{Method: "GET", Path: "/api/v1/players/Fortnite/tokens", Service: "Stats & Events", Description: "Player competitive/event tokens"},
		{Method: "GET", Path: "/api/v1/leaderboards/Fortnite/{eventId}/{eventWindowId}/{accountId}", Service: "Stats & Events", Description: "Event, cohort, group, and global leaderboards"},
		{Method: "GET", Path: "/fortnite/api/version", Service: "Status", Description: "Fortnite server version & build metadata"},
		{Method: "GET", Path: "/hotconfigs/v2/livefn.json", Service: "Misc", Description: "Fortnite hotconfigs"},
		{Method: "POST", Path: "/region/check", Service: "Misc", Description: "Region geolocation check"},
		{Method: "GET", Path: "/api/fortnite/config", Service: "Misc", Description: "Inspect or update Nihon Fortnite gameserver IP/port, V-Bucks, and level"},
	}
}
