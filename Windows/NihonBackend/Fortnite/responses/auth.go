package responses

import (
	"encoding/base64"
	"net/http"
	"strings"
	"time"

	"nihon/backend/Fortnite/config"
	"nihon/backend/Fortnite/profile"
)

func extractClientID(r *http.Request) string {
	auth := r.Header.Get("Authorization")
	if strings.HasPrefix(strings.ToLower(auth), "basic ") {
		raw, err := base64.StdEncoding.DecodeString(strings.TrimSpace(auth[6:]))
		if err == nil {
			parts := strings.SplitN(string(raw), ":", 2)
			if len(parts) > 0 && parts[0] != "" {
				return parts[0]
			}
		}
	}
	if cid := r.FormValue("client_id"); cid != "" {
		return cid
	}
	return config.DefaultClientID
}

func resolveAccountForLogin(s *profile.Store, r *http.Request) *profile.Account {
	username := strings.TrimSpace(r.FormValue("username"))
	exchangeCode := strings.TrimSpace(r.FormValue("exchange_code"))
	refreshTok := strings.TrimSpace(r.FormValue("refresh_token"))
	accountID := strings.TrimSpace(r.FormValue("account_id"))
	code := strings.TrimSpace(r.FormValue("code"))

	if exchangeCode != "" {
		if mapped, ok := s.ExchangeCodes[exchangeCode]; ok && mapped != "" {
			return s.GetOrCreateAccountLocked(mapped, "")
		}
	}
	if code != "" {
		if mapped, ok := s.ExchangeCodes[code]; ok && mapped != "" {
			return s.GetOrCreateAccountLocked(mapped, "")
		}
	}
	if refreshTok != "" {
		if sub := profile.ParseJWTSub(refreshTok); sub != "" {
			return s.GetOrCreateAccountLocked(sub, "")
		}
		if rec, ok := s.Tokens[refreshTok]; ok {
			return s.GetOrCreateAccountLocked(rec.AccountID, rec.DisplayName)
		}
	}
	if accountID != "" {
		return s.GetOrCreateAccountLocked(accountID, "")
	}
	if username != "" {
		dn := username
		if idx := strings.Index(dn, "@"); idx > 0 {
			dn = dn[:idx]
		}
		return s.GetOrCreateAccountLocked("", dn)
	}
	return s.DefaultAccountLocked()
}

// POST /epic/oauth/v2/token (Auth Epic v2)
func HandleEpicOAuthV2Token(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	_ = r.ParseForm()
	grantType := r.FormValue("grant_type")
	scope := r.FormValue("scope")
	if scope == "" {
		scope = "basic_profile friends_list openid presence"
	}
	clientID := extractClientID(r)
	now := time.Now().UTC()

	s.Mu.Lock()
	acc := resolveAccountForLogin(s, r)
	tok := s.IssueTokenLocked(acc, clientID, scope, true)
	s.Mu.Unlock()

	if grantType == "client_credentials" {
		WriteJSON(w, http.StatusOK, map[string]any{
			"scope":          scope,
			"token_type":     "bearer",
			"access_token":   tok.AccessToken,
			"expires_in":     28800,
			"expires_at":     tok.ExpiresAt.Format("2006-01-02T15:04:05.000Z"),
			"client_id":      clientID,
			"application_id": config.DefaultAppID,
		})
		return
	}

	idToken := profile.MakeJWT(map[string]any{
		"sub":   acc.AccountID,
		"dn":    acc.DisplayName,
		"aud":   clientID,
		"iss":   "https://api.epicgames.dev/epic/oauth/v1",
		"iat":   now.Unix(),
		"exp":   tok.ExpiresAt.Unix(),
		"nonce": r.FormValue("nonce"),
	})

	WriteJSON(w, http.StatusOK, map[string]any{
		"scope":               scope,
		"token_type":          "bearer",
		"access_token":        tok.AccessToken,
		"refresh_token":       tok.RefreshToken,
		"id_token":            idToken,
		"expires_in":          28800,
		"expires_at":          tok.ExpiresAt.Format("2006-01-02T15:04:05.000Z"),
		"refresh_expires_in":  86400,
		"refresh_expires_at":  now.Add(24 * time.Hour).Format("2006-01-02T15:04:05.000Z"),
		"account_id":          acc.AccountID,
		"client_id":           clientID,
		"application_id":      config.DefaultAppID,
		"selected_account_id": acc.AccountID,
		"merged_accounts":     []any{},
		"acr":                 "AAL1",
		"auth_time":           now.Format("2006-01-02T15:04:05.000Z"),
	})
}

// POST/GET /epic/oauth/v2/tokenInfo
func HandleEpicOAuthV2TokenInfo(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	_ = r.ParseForm()
	s.Mu.RLock()
	aid := profile.ParseJWTSub(r.FormValue("token"))
	if aid == "" {
		aid = s.ResolveAccountIDFromAuthLocked(r.Header.Get("Authorization"))
	}
	acc := s.Accounts[aid]
	if acc == nil {
		acc = s.Accounts[s.DefaultAccID]
	}
	s.Mu.RUnlock()

	WriteJSON(w, http.StatusOK, map[string]any{
		"active":         true,
		"scope":          "basic_profile friends_list openid presence",
		"token_type":     "bearer",
		"expires_in":     28800,
		"expires_at":     profile.FutureISO(8 * time.Hour),
		"account_id":     acc.AccountID,
		"client_id":      config.DefaultClientID,
		"application_id": config.DefaultAppID,
	})
}

// POST /epic/oauth/v2/revoke
func HandleEpicOAuthV2Revoke(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	_ = r.ParseForm()
	tok := r.FormValue("token")
	if tok != "" {
		s.Mu.Lock()
		delete(s.Tokens, tok)
		s.Mu.Unlock()
	}
	w.WriteHeader(http.StatusNoContent)
}

// GET /epic/oauth/v2/exchange & /account/api/oauth/exchange
func HandleOAuthExchange(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	s.Mu.Lock()
	aid := s.ResolveAccountIDFromAuthLocked(r.Header.Get("Authorization"))
	code := profile.RandomHex(16)
	s.ExchangeCodes[code] = aid
	s.Mu.Unlock()

	consuming := r.URL.Query().Get("consumingClientId")
	if consuming == "" {
		consuming = config.DefaultClientID
	}
	WriteJSON(w, http.StatusOK, map[string]any{
		"expiresInSeconds":  299,
		"code":              code,
		"creatingClientId":  config.DefaultClientID,
		"consumingClientId": consuming,
	})
}

// POST /auth/v1/oauth/token (EOS Connect for Fortnite)
func HandleEOSConnectToken(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	_ = r.ParseForm()
	grantType := r.FormValue("grant_type")
	deploymentID := r.FormValue("deployment_id")
	if deploymentID == "" {
		deploymentID = config.DefaultDeploymentID
	}
	nonce := r.FormValue("nonce")
	now := time.Now().UTC()
	exp := now.Add(2 * time.Hour)

	s.Mu.Lock()
	sub := profile.ParseJWTSub(r.FormValue("external_auth_token"))
	acc := s.GetOrCreateAccountLocked(sub, "")
	puid := acc.ProductUserID
	s.Mu.Unlock()

	claims := map[string]any{
		"pfdid": deploymentID,
		"pfpid": config.DefaultProductID,
		"pfsid": config.DefaultSandboxID,
		"iss":   "https://api.epicgames.dev/auth/v1/oauth",
		"iat":   now.Unix(),
		"exp":   exp.Unix(),
		"sub":   puid,
	}
	if nonce != "" {
		claims["nonce"] = nonce
	}
	resp := map[string]any{
		"access_token":    profile.MakeJWT(claims),
		"token_type":      "bearer",
		"expires_at":      exp.Format("2006-01-02T15:04:05.000Z"),
		"expires_in":      7200,
		"features":        []string{"AntiCheat", "Connect", "ContentService", "Ecom", "Inventories", "Leaderboards", "Lobbies", "Matchmaking", "Metrics", "PlayerDataStorage", "Stats"},
		"organization_id": config.DefaultOrgID,
		"product_id":      config.DefaultProductID,
		"sandbox_id":      config.DefaultSandboxID,
		"deployment_id":   deploymentID,
	}
	if grantType == "external_auth" {
		if nonce == "" {
			nonce = profile.RandomHex(11)
		}
		resp["nonce"] = nonce
		resp["organization_user_id"] = puid
		resp["product_user_id"] = puid
		resp["product_user_id_created"] = false
		resp["id_token"] = profile.MakeJWT(map[string]any{
			"sub":   puid,
			"aud":   config.DefaultClientID,
			"pfdid": deploymentID,
			"nonce": nonce,
			"iat":   now.Unix(),
			"exp":   exp.Unix(),
		})
	}
	WriteJSON(w, http.StatusOK, resp)
}

// GET /sdk/v1/default & /sdk/v1/product/{productId} (Fortnite EOS SDK config)
func HandleFortniteSDKConfig(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	addr := s.BoundAddr()
	base := "http://" + addr
	wsBase := "ws://" + addr
	WriteJSON(w, http.StatusOK, map[string]any{
		"client": map[string]any{
			"BaseService": map[string]any{
				"HttpRetryLimit": 4,
			},
			"RateLimiter": map[string]any{
				"MessageCount": 300,
				"TimeIntervalInSeconds": 60,
			},
		},
		"services": map[string]any{
			"RTCService": map[string]any{
				"BaseUrl": base,
			},
			"DataStorageService": map[string]any{
				"BaseUrl": base,
			},
			"AccountsEpicIdService": map[string]any{
				"BaseUrl": base,
			},
			"MetricsService": map[string]any{
				"BaseUrl": base,
			},
			"EcommerceService": map[string]any{
				"BaseUrl": base,
			},
			"KWSService": map[string]any{
				"BaseUrl": base,
			},
			"AntiCheatService": map[string]any{
				"BaseUrl": base,
			},
			"LobbyService": map[string]any{
				"BaseUrl":      base,
				"WebSocketUrl": wsBase + "/ws/eos/lobby",
			},
			"StatsAchievementsService": map[string]any{
				"BaseUrl": base,
			},
			"PriceEngineService": map[string]any{
				"BaseUrl": base,
			},
			"AccountsService": map[string]any{
				"BaseUrl": base,
			},
			"EcomService": map[string]any{
				"BaseUrl": base,
			},
			"SessionsService": map[string]any{
				"BaseUrl": base,
			},
			"PresenceService": map[string]any{
				"BaseUrl": base,
			},
			"FriendsService": map[string]any{
				"BaseUrl": base,
			},
			"UserInfoService": map[string]any{
				"BaseUrl": base,
			},
			"ConnectService": map[string]any{
				"BaseUrl": base,
			},
			"StompService": map[string]any{
				"BaseUrl": wsBase + "/ws/eos/stomp",
			},
		},
		"watermark": 1,
	})
}

// POST /account/api/oauth/token (Classic Fortnite OAuth)
func HandleAccountOAuthToken(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	_ = r.ParseForm()
	grantType := r.FormValue("grant_type")
	clientID := extractClientID(r)
	now := time.Now().UTC()

	s.Mu.Lock()
	acc := resolveAccountForLogin(s, r)
	tok := s.IssueTokenLocked(acc, clientID, "basic_profile friends_list openid presence", false)
	s.Mu.Unlock()

	if grantType == "client_credentials" {
		WriteJSON(w, http.StatusOK, map[string]any{
			"access_token":    tok.AccessToken,
			"expires_in":      28800,
			"expires_at":      tok.ExpiresAt.Format("2006-01-02T15:04:05.000Z"),
			"token_type":      "bearer",
			"client_id":       clientID,
			"internal_client": true,
			"client_service":  "fortnite",
		})
		return
	}

	WriteJSON(w, http.StatusOK, map[string]any{
		"access_token":       tok.AccessToken,
		"expires_in":         28800,
		"expires_at":         tok.ExpiresAt.Format("2006-01-02T15:04:05.000Z"),
		"token_type":         "bearer",
		"refresh_token":      tok.RefreshToken,
		"refresh_expires":    86400,
		"refresh_expires_at": now.Add(24 * time.Hour).Format("2006-01-02T15:04:05.000Z"),
		"account_id":         acc.AccountID,
		"client_id":          clientID,
		"internal_client":    true,
		"client_service":     "fortnite",
		"displayName":        acc.DisplayName,
		"app":                "fortnite",
		"in_app_id":          acc.AccountID,
		"device_id":          profile.RandomHex(16),
	})
}

// GET /account/api/oauth/verify
func HandleAccountOAuthVerify(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	auth := strings.TrimSpace(r.Header.Get("Authorization"))
	tokStr := auth
	if strings.HasPrefix(strings.ToLower(tokStr), "bearer ") {
		tokStr = strings.TrimSpace(tokStr[7:])
	}

	s.Mu.Lock()
	aid := s.ResolveAccountIDFromAuthLocked(auth)
	acc := s.GetOrCreateAccountLocked(aid, "")
	s.Mu.Unlock()

	WriteJSON(w, http.StatusOK, map[string]any{
		"token":           tokStr,
		"session_id":      profile.RandomHex(16),
		"token_type":      "bearer",
		"client_id":       config.DefaultClientID,
		"internal_client": true,
		"client_service":  "fortnite",
		"account_id":      acc.AccountID,
		"expires_in":      28800,
		"expires_at":      profile.FutureISO(8 * time.Hour),
		"auth_method":     "exchange_code",
		"display_name":    acc.DisplayName,
		"app":             "fortnite",
		"in_app_id":       acc.AccountID,
	})
}

// DELETE /account/api/oauth/sessions/kill...
func HandleKillSessions(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	w.WriteHeader(http.StatusNoContent)
}

// GET /account/api/public/account & /account/api/public/account/{accountId} & /displayName/{dn}
func HandlePublicAccount(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	p := r.URL.Path
	s.Mu.Lock()
	defer s.Mu.Unlock()

	if strings.HasPrefix(p, "/account/api/public/account/displayName/") {
		dn := strings.TrimPrefix(p, "/account/api/public/account/displayName/")
		acc := s.GetOrCreateAccountLocked("", dn)
		WriteJSON(w, http.StatusOK, map[string]any{
			"id":            acc.AccountID,
			"displayName":   acc.DisplayName,
			"externalAuths": map[string]any{},
		})
		return
	}

	if strings.HasSuffix(p, "/externalAuths") {
		WriteJSON(w, http.StatusOK, []any{})
		return
	}

	if strings.HasSuffix(p, "/deviceAuth") {
		if r.Method == http.MethodPost {
			WriteJSON(w, http.StatusOK, map[string]any{
				"deviceId":  profile.RandomHex(16),
				"accountId": s.DefaultAccID,
				"secret":    profile.RandomHex(24),
				"created":   map[string]any{"location": "Nihon", "ipAddress": "127.0.0.1", "dateTime": profile.NowISO()},
			})
			return
		}
		WriteJSON(w, http.StatusOK, []any{})
		return
	}

	if p == "/account/api/public/account" {
		ids := r.URL.Query()["accountId"]
		if len(ids) == 0 {
			acc := s.DefaultAccountLocked()
			ids = []string{acc.AccountID}
		}
		out := make([]map[string]any, 0, len(ids))
		for _, id := range ids {
			for _, part := range strings.Split(id, ",") {
				part = strings.TrimSpace(part)
				if part == "" {
					continue
				}
				acc := s.GetOrCreateAccountLocked(part, "")
				out = append(out, map[string]any{
					"id":            acc.AccountID,
					"displayName":   acc.DisplayName,
					"externalAuths": map[string]any{},
				})
			}
		}
		WriteJSON(w, http.StatusOK, out)
		return
	}

	// Single account lookup: /account/api/public/account/{accountId}
	aid := strings.TrimPrefix(p, "/account/api/public/account/")
	aid = strings.SplitN(aid, "/", 2)[0]
	acc := s.GetOrCreateAccountLocked(aid, "")
	WriteJSON(w, http.StatusOK, map[string]any{
		"id":                         acc.AccountID,
		"displayName":                acc.DisplayName,
		"name":                       acc.DisplayName,
		"email":                      acc.Email,
		"failedLoginAttempts":        0,
		"lastLogin":                  profile.NowISO(),
		"numberOfDisplayNameChanges": 0,
		"ageGroup":                   "UNKNOWN",
		"headless":                   false,
		"country":                    acc.Country,
		"lastName":                   "Nihon",
		"preferredLanguage":          acc.PreferredLanguage,
		"canUpdateDisplayName":       true,
		"tfaEnabled":                 true,
		"emailVerified":              true,
		"minorVerified":              false,
		"minorExpected":              false,
		"minorStatus":                "NOT_MINOR",
		"cabinedMode":                false,
		"hasHashedEmail":             false,
	})
}

// GET /epic/id/v2/sdk/accounts
func HandleEpicSDKAccounts(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	s.Mu.Lock()
	defer s.Mu.Unlock()

	ids := append([]string{}, r.URL.Query()["accountId"]...)
	ids = append(ids, r.URL.Query()["accountIds"]...)
	if len(ids) == 0 {
		ids = []string{s.DefaultAccID}
	}
	out := make([]map[string]any, 0, len(ids))
	for _, raw := range ids {
		for _, id := range strings.Split(raw, ",") {
			id = strings.TrimSpace(id)
			if id == "" {
				continue
			}
			acc := s.GetOrCreateAccountLocked(id, "")
			out = append(out, map[string]any{
				"accountId":         acc.AccountID,
				"displayName":       acc.DisplayName,
				"preferredLanguage": acc.PreferredLanguage,
				"linkedAccounts":    []any{},
				"country":           acc.Country,
				"cabinedMode":       false,
			})
		}
	}
	WriteJSON(w, http.StatusOK, out)
}

func HandleLightswitchStatus(w http.ResponseWriter, r *http.Request) {
	entry := map[string]any{
		"serviceInstanceId":  "fortnite",
		"status":             "UP",
		"message":            "Nihon Fortnite Backend is UP",
		"maintenanceUri":     nil,
		"overrideCatalogIds": []string{"a7f138b2e51945ffbfdacc1af0541053"},
		"allowedActions":     []string{"PLAY", "DOWNLOAD"},
		"banned":             false,
		"launcherInfoDTO": map[string]any{
			"appName":       "Fortnite",
			"catalogItemId": "4fe75bbc5a674f4f9b356b5c90567da5",
			"namespace":     "fn",
		},
	}
	if strings.Contains(r.URL.Path, "/bulk/") {
		WriteJSON(w, http.StatusOK, []any{entry})
		return
	}
	WriteJSON(w, http.StatusOK, entry)
}

func HandleVersionCheck(w http.ResponseWriter, r *http.Request) {
	WriteJSON(w, http.StatusOK, map[string]any{"type": "NO_UPDATE"})
}

func HandleWaitingRoom(w http.ResponseWriter, r *http.Request) {
	w.WriteHeader(http.StatusNoContent)
}

func HandleEula(w http.ResponseWriter, r *http.Request) {
	if r.Method == http.MethodPost {
		w.WriteHeader(http.StatusNoContent)
		return
	}
	WriteJSON(w, http.StatusOK, map[string]any{})
}
