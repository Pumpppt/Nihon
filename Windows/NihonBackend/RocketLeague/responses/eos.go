package responses

import (
	"crypto/md5"
	"encoding/hex"
	"encoding/json"
	"fmt"
	"io"
	"net/http"
	"strings"
	"time"

	"nihon/backend/RocketLeague/config"
	"nihon/backend/RocketLeague/profile"
)

func HandleSDKConfig(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	addr := s.BoundAddr()
	body := string(config.SDKDefaultJSON)
	body = strings.ReplaceAll(body, "wss://connect.epicgames.dev/v2", "ws://"+addr+"/ws/eos/epicconnect")
	body = strings.ReplaceAll(body, "wss://connect.epicgames.dev", "ws://"+addr+"/ws/eos/epicconnect")
	body = strings.ReplaceAll(body, "wss://api.epicgames.dev/notifications/v1/`deploymentid`/connect", "ws://"+addr+"/ws/eos/stomp")
	body = strings.ReplaceAll(body, "wss://api.epicgames.dev/lobby/v1/`deploymentId/lobbies/connect", "ws://"+addr+"/ws/eos/lobby")
	w.Header().Set("Content-Type", "application/json")
	w.WriteHeader(http.StatusOK)
	_, _ = w.Write([]byte(body))
}

func HandleEOSConnectToken(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	_ = r.ParseForm()
	grantType := r.FormValue("grant_type")
	deploymentID := r.FormValue("deployment_id")
	if deploymentID == "" {
		deploymentID = config.DefaultDeploymentID
	}
	nonce := r.FormValue("nonce")

	now := time.Now().UTC()
	exp := now.Add(time.Hour)

	extToken := r.FormValue("external_auth_token")
	subAccountID := profile.ParseJWTSub(extToken)

	s.Mu.Lock()
	var acc *profile.AccountRecord
	if subAccountID != "" {
		acc = s.UpsertAccountLocked(subAccountID, "")
	} else {
		acc = s.UpsertAccountLocked(s.Profile.AccountID, s.Profile.DisplayName)
	}
	puid := acc.ProductUserID
	orgUID := acc.OrganizationUserID
	s.Mu.Unlock()

	features := []string{
		"AccountCreation",
		"AntiCheat",
		"Connect",
		"Ecom",
		"Leaderboards",
		"Lobbies",
		"Metrics",
		"PlayerDataStorage",
		"Stats",
	}

	claims := map[string]any{
		"pfdid": deploymentID,
		"pfpid": config.DefaultProductID,
		"pfsid": config.DefaultSandboxID,
		"iss":   "https://api.epicgames.dev/auth/v1/oauth",
		"iat":   now.Unix(),
		"exp":   exp.Unix(),
	}
	if grantType == "external_auth" {
		claims["sub"] = puid
	} else {
		claims["aud"] = config.DefaultClientID
	}
	if nonce != "" {
		claims["nonce"] = nonce
	}
	accessToken := profile.MakeFakeJWT(claims)

	resp := map[string]any{
		"access_token":    accessToken,
		"token_type":      "bearer",
		"expires_at":      exp.Format("2006-01-02T15:04:05.000Z"),
		"expires_in":      3599,
		"features":        features,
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
		resp["organization_user_id"] = orgUID
		resp["product_user_id"] = puid
		resp["product_user_id_created"] = false
		resp["id_token"] = profile.MakeFakeJWT(map[string]any{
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

func HandleEpicOAuthToken(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	_ = r.ParseForm()
	scope := r.FormValue("scope")
	if scope == "" {
		scope = "basic_profile friends_list country openid friends_management presence"
	}

	now := time.Now().UTC()
	exp := now.Add(2 * time.Hour)
	refreshExp := now.Add(8 * time.Hour)

	refreshSub := profile.ParseJWTSub(r.FormValue("refresh_token"))
	exchangeCode := strings.TrimSpace(r.FormValue("exchange_code"))

	s.Mu.Lock()
	var acc *profile.AccountRecord
	if exchangeCode != "" {
		if mappedID, ok := s.ExchangeCodes[exchangeCode]; ok && mappedID != "" {
			acc = s.UpsertAccountLocked(mappedID, "")
		}
	}
	if acc == nil && refreshSub != "" {
		acc = s.UpsertAccountLocked(refreshSub, "")
	}
	if acc == nil {
		acc = s.UpsertAccountLocked(s.Profile.AccountID, s.Profile.DisplayName)
	}
	accountID := acc.AccountID
	displayName := acc.DisplayName
	s.Mu.Unlock()

	accessToken := profile.MakeFakeJWT(map[string]any{
		"sub":   accountID,
		"dn":    displayName,
		"clid":  config.DefaultClientID,
		"appid": config.DefaultAppID,
		"scp":   scope,
		"iat":   now.Unix(),
		"exp":   exp.Unix(),
	})
	refreshToken := profile.MakeFakeJWT(map[string]any{
		"sub": accountID,
		"typ": "refresh",
		"iat": now.Unix(),
		"exp": refreshExp.Unix(),
	})
	idToken := profile.MakeFakeJWT(map[string]any{
		"sub": accountID,
		"dn":  displayName,
		"aud": config.DefaultClientID,
		"iss": "https://api.epicgames.dev/epic/oauth/v1",
		"iat": now.Unix(),
		"exp": exp.Unix(),
	})

	WriteJSON(w, http.StatusOK, map[string]any{
		"scope":               scope,
		"token_type":          "bearer",
		"access_token":        accessToken,
		"refresh_token":       refreshToken,
		"id_token":            idToken,
		"expires_in":          7200,
		"expires_at":          exp.Format("2006-01-02T15:04:05.000Z"),
		"refresh_expires_in":  28800,
		"refresh_expires_at":  refreshExp.Format("2006-01-02T15:04:05.000Z"),
		"account_id":          accountID,
		"client_id":           config.DefaultClientID,
		"application_id":      config.DefaultAppID,
		"selected_account_id": accountID,
		"merged_accounts":     []any{},
		"acr":                 "AAL1",
		"auth_time":           now.Format("2006-01-02T15:04:05.000Z"),
	})
}

func HandleEpicOAuthExchange(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	consuming := r.URL.Query().Get("consumingClientId")
	if consuming == "" {
		consuming = config.DefaultClientID
	}
	WriteJSON(w, http.StatusOK, map[string]any{
		"expiresInSeconds":  299,
		"code":              profile.RandomHex(16),
		"creatingClientId":  config.DefaultClientID,
		"consumingClientId": consuming,
	})
}

func HandleEpicTokenInfo(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	_ = r.ParseForm()
	now := time.Now().UTC()
	exp := now.Add(2 * time.Hour)

	accountID := profile.ParseJWTSub(r.FormValue("token"))
	if accountID == "" {
		accountID = profile.ParseJWTSub(r.Header.Get("Authorization"))
	}
	if accountID == "" {
		s.Mu.RLock()
		accountID = s.Profile.AccountID
		s.Mu.RUnlock()
	}

	WriteJSON(w, http.StatusOK, map[string]any{
		"active":         true,
		"scope":          "basic_profile friends_list country openid friends_management presence",
		"token_type":     "bearer",
		"expires_in":     7200,
		"expires_at":     exp.Format("2006-01-02T15:04:05.000Z"),
		"account_id":     accountID,
		"client_id":      config.DefaultClientID,
		"application_id": config.DefaultAppID,
	})
}

func HandleEpicAccounts(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	s.Mu.RLock()
	defer s.Mu.RUnlock()

	if dnQuery := strings.TrimSpace(r.URL.Query().Get("displayName")); dnQuery != "" {
		matches := s.FindAccountsByDisplayNameLocked(dnQuery)
		out := make([]map[string]any, 0, len(matches))
		for _, rec := range matches {
			out = append(out, map[string]any{
				"accountId":         rec.AccountID,
				"displayName":       rec.DisplayName,
				"preferredLanguage": rec.PreferredLanguage,
				"linkedAccounts":    []any{},
				"country":           rec.Country,
				"cabinedMode":       false,
			})
		}
		WriteJSON(w, http.StatusOK, out)
		return
	}

	rawIDs := append([]string{}, r.URL.Query()["accountId"]...)
	rawIDs = append(rawIDs, r.URL.Query()["accountIds"]...)
	ids := make([]string, 0, len(rawIDs))
	for _, raw := range rawIDs {
		for _, part := range strings.Split(raw, ",") {
			if p := strings.TrimSpace(part); p != "" {
				ids = append(ids, p)
			}
		}
	}
	if len(ids) == 0 {
		ids = []string{s.Profile.AccountID}
	}

	out := make([]map[string]any, 0, len(ids))
	for _, id := range ids {
		if rec := s.FindAccountByIDLocked(id); rec != nil {
			out = append(out, map[string]any{
				"accountId":         rec.AccountID,
				"displayName":       rec.DisplayName,
				"preferredLanguage": rec.PreferredLanguage,
				"linkedAccounts":    []any{},
				"country":           rec.Country,
				"cabinedMode":       false,
			})
			continue
		}
		dn := s.Profile.DisplayName
		if id != s.Profile.AccountID {
			if len(id) >= 6 {
				dn = "Player_" + id[:6]
			} else {
				dn = id
			}
		}
		out = append(out, map[string]any{
			"accountId":         id,
			"displayName":       dn,
			"preferredLanguage": s.Profile.PreferredLanguage,
			"linkedAccounts":    []any{},
			"country":           s.Profile.Country,
			"cabinedMode":       false,
		})
	}
	WriteJSON(w, http.StatusOK, out)
}

func HandleClientEula(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	WriteJSON(w, http.StatusOK, map[string]any{
		"requiredKeys": []string{"epicgames_tos"},
	})
}

func HandleProductUsersSearch(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	var body struct {
		ProductUserIds []string `json:"productUserIds"`
	}
	_ = json.NewDecoder(r.Body).Decode(&body)

	s.Mu.RLock()
	defer s.Mu.RUnlock()

	if len(body.ProductUserIds) == 0 {
		body.ProductUserIds = []string{s.Profile.ProductUserID}
	}

	users := make(map[string]any, len(body.ProductUserIds))
	now := time.Now().UTC().Format(time.RFC3339)
	for _, puid := range body.ProductUserIds {
		accID := s.Profile.AccountID
		dn := s.Profile.DisplayName
		if rec := s.FindAccountByPUIDLocked(puid); rec != nil {
			accID = rec.AccountID
			dn = rec.DisplayName
		}
		users[puid] = map[string]any{
			"accounts": []map[string]any{
				{
					"accountId":          accID,
					"displayName":        dn,
					"identityProviderId": "epicgames",
					"lastLogin":          now,
				},
			},
		}
	}
	WriteJSON(w, http.StatusOK, map[string]any{
		"productUsers": users,
	})
}

func HandleExternalAccounts(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	ids := r.URL.Query()["accountId"]
	s.Mu.RLock()
	defer s.Mu.RUnlock()

	out := make(map[string]string, len(ids))
	for _, id := range ids {
		if rec := s.FindAccountByIDLocked(id); rec != nil {
			out[id] = rec.ProductUserID
		} else {
			out[id] = profile.DeterministicPUID(id)
		}
	}
	WriteJSON(w, http.StatusOK, map[string]any{
		"ids": out,
	})
}

func HandleFriends(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	trimmed := strings.TrimPrefix(r.URL.Path, "/epic/friends/v1/")
	trimmed = strings.Trim(trimmed, "/")
	parts := strings.Split(trimmed, "/")
	if len(parts) == 0 || parts[0] == "" {
		WriteJSON(w, http.StatusOK, map[string]any{"friends": []any{}, "incoming": []any{}, "outgoing": []any{}, "blockList": []any{}})
		return
	}

	accountID := parts[0]

	if len(parts) >= 2 && parts[1] == "blocklist" {
		WriteJSON(w, http.StatusOK, []any{})
		return
	}

	if len(parts) >= 3 && parts[1] == "friends" {
		friendID := parts[2]
		switch r.Method {
		case http.MethodPost:
			res := s.AddOrAcceptFriend(accountID, friendID)
			if res == "invalid" {
				WriteJSON(w, http.StatusBadRequest, map[string]any{
					"errorCode":    "errors.com.epicgames.friends.cannot_friend_self",
					"errorMessage": "Cannot add yourself as a friend",
				})
				return
			}
			NotifyFriendEvent(accountID, friendID, res)
			if res == "accepted" || res == "friends" {
				for _, pair := range [][2]string{{accountID, friendID}, {friendID, accountID}} {
					if IsAccountOnline(pair[0]) {
						s.Mu.RLock()
						acc := s.FindAccountByIDLocked(pair[0])
						status, activity, cid := "online", "Main Menu", ""
						var props map[string]any
						if acc != nil {
							if acc.PresenceStatus != "" {
								status = acc.PresenceStatus
							}
							if acc.PresenceActivity != "" {
								activity = acc.PresenceActivity
							}
							cid = acc.PresenceConnID
							props = acc.PresenceProps
						}
						s.Mu.RUnlock()
						NotifyPresenceUpdate(s, pair[0], status, activity, cid, props)
					}
				}
			}
			w.WriteHeader(http.StatusNoContent)
			return
		case http.MethodDelete:
			kind := s.RemoveFriend(accountID, friendID)
			NotifyFriendRemoval(accountID, friendID, kind)
			w.WriteHeader(http.StatusNoContent)
			return
		}
	}

	summary := s.GetFriendSummary(accountID)
	if len(parts) == 2 {
		switch parts[1] {
		case "friends":
			WriteJSON(w, http.StatusOK, summary["friends"])
			return
		case "incoming":
			WriteJSON(w, http.StatusOK, summary["incoming"])
			return
		case "outgoing":
			WriteJSON(w, http.StatusOK, summary["outgoing"])
			return
		}
	}

	WriteJSON(w, http.StatusOK, summary)
}

func HandlePresence(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	trimmed := strings.TrimPrefix(r.URL.Path, "/epic/presence/v1/")
	parts := strings.Split(strings.Trim(trimmed, "/"), "/")
	ns := config.DefaultDeploymentID
	if len(parts) >= 1 && parts[0] != "" {
		ns = parts[0]
	}
	accountID := ""
	if len(parts) >= 2 {
		accountID = parts[1]
	}
	if accountID == "" {
		accountID = profile.ParseJWTSub(r.Header.Get("Authorization"))
	}
	connID := "local-conn"
	if len(parts) >= 4 && parts[3] != "" {
		connID = parts[3]
	}

	if r.Method == http.MethodDelete {
		s.Mu.Lock()
		acc := s.UpsertAccountLocked(accountID, "")
		acc.PresenceStatus = "offline"
		s.Mu.Unlock()
		NotifyPresenceUpdate(s, accountID, "offline", "", connID, nil)
		w.WriteHeader(http.StatusNoContent)
		return
	}

	if r.Method == http.MethodGet {
		s.Mu.RLock()
		acc := s.FindAccountByIDLocked(accountID)
		online := IsAccountOnline(accountID)
		status := "offline"
		activity := ""
		props := map[string]any{}
		storedConn := connID
		if online {
			status = "online"
			activity = "Main Menu"
		}
		if acc != nil {
			if online && acc.PresenceStatus != "" {
				status = acc.PresenceStatus
			}
			if acc.PresenceActivity != "" {
				activity = acc.PresenceActivity
			}
			if acc.PresenceConnID != "" {
				storedConn = acc.PresenceConnID
			}
			if len(acc.PresenceProps) > 0 {
				props = acc.PresenceProps
			}
		}
		s.Mu.RUnlock()

		WriteJSON(w, http.StatusOK, map[string]any{
			"own": map[string]any{
				"accountId": accountID,
				"status":    status,
				"perNs": []map[string]any{
					{
						"productId": config.DefaultProductID,
						"appId":     config.DefaultAppID,
						"status":    status,
						"activity":  map[string]any{"value": activity},
						"ns":        ns,
						"props":     props,
						"conns": []map[string]any{
							{
								"id":    storedConn,
								"props": map[string]any{},
							},
						},
					},
				},
			},
		})
		return
	}

	var req struct {
		Status   string `json:"status"`
		Activity struct {
			Value string `json:"value"`
		} `json:"activity"`
		Props map[string]any `json:"props"`
		Conn  struct {
			Props map[string]any `json:"props"`
		} `json:"conn"`
	}
	_ = json.NewDecoder(r.Body).Decode(&req)

	if req.Props == nil {
		req.Props = map[string]any{}
	}
	if req.Conn.Props == nil {
		req.Conn.Props = map[string]any{}
	}

	s.Mu.Lock()
	acc := s.UpsertAccountLocked(accountID, "")
	if req.Status != "" {
		acc.PresenceStatus = req.Status
		if acc.AccountID == s.Profile.AccountID {
			s.Profile.PresenceStatus = req.Status
		}
	} else if acc.PresenceStatus == "" || acc.PresenceStatus == "offline" {
		acc.PresenceStatus = "online"
	}
	if req.Activity.Value != "" {
		acc.PresenceActivity = req.Activity.Value
		if acc.AccountID == s.Profile.AccountID {
			s.Profile.PresenceActivity = req.Activity.Value
		}
	}
	acc.PresenceConnID = connID
	if len(req.Props) > 0 {
		copied := make(map[string]any, len(req.Props))
		for k, v := range req.Props {
			copied[k] = v
		}
		acc.PresenceProps = copied
	}
	accCopy := *acc
	s.Mu.Unlock()

	NotifyPresenceUpdate(s, accCopy.AccountID, accCopy.PresenceStatus, accCopy.PresenceActivity, connID, req.Props)

	WriteJSON(w, http.StatusOK, map[string]any{
		"own": map[string]any{
			"accountId": accCopy.AccountID,
			"status":    accCopy.PresenceStatus,
			"perNs": []map[string]any{
				{
					"productId": config.DefaultProductID,
					"appId":     config.DefaultAppID,
					"status":    accCopy.PresenceStatus,
					"activity":  map[string]any{"value": accCopy.PresenceActivity},
					"ns":        ns,
					"props":     req.Props,
					"conns": []map[string]any{
						{
							"id":    connID,
							"props": req.Conn.Props,
						},
					},
				},
			},
		},
	})
}

func HandlePublicKey(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	var req struct {
		Algorithm string `json:"algorithm"`
		Key       string `json:"key"`
	}
	_ = json.NewDecoder(r.Body).Decode(&req)

	callerAccID := profile.ParseJWTSub(r.Header.Get("Authorization"))
	s.Mu.RLock()
	accID := s.Profile.AccountID
	puid := s.Profile.ProductUserID
	if callerAccID != "" {
		if rec := s.FindAccountByIDLocked(callerAccID); rec != nil {
			accID = rec.AccountID
			puid = rec.ProductUserID
		} else {
			accID = callerAccID
		}
	}
	s.Mu.RUnlock()

	now := time.Now().UTC()
	exp := now.Add(60 * 24 * time.Hour)
	expStr := exp.Format(time.RFC3339Nano)
	keyGUID := fmt.Sprintf("%s-%s-%s-%s-%s", profile.RandomHex(4), profile.RandomHex(2), profile.RandomHex(2), profile.RandomHex(2), profile.RandomHex(6))
	kid := "20230621"
	isEAS := strings.Contains(r.URL.Path, "/eas")

	var claims map[string]any
	if isEAS {
		claims = map[string]any{
			"account_id": accID,
			"generated":  now.Unix(),
			"key_guid":   keyGUID,
			"kid":        kid,
			"key":        req.Key,
			"expiration": expStr,
			"type":       "legacy",
		}
	} else {
		claims = map[string]any{
			"client_role":     "GameServer",
			"deployment_id":   config.DefaultDeploymentID,
			"organization_id": config.DefaultOrgID,
			"product_user_id": puid,
			"sandbox_id":      config.DefaultSandboxID,
			"product_id":      config.DefaultProductID,
			"environment":     "prod",
			"generated":       now.Unix(),
			"key_guid":        keyGUID,
			"kid":             kid,
			"key":             req.Key,
			"expiration":      expStr,
			"type":            "eos",
		}
	}

	resp := map[string]any{
		"key":        req.Key,
		"key_guid":   keyGUID,
		"kid":        kid,
		"expiration": expStr,
		"jwt":        profile.MakeFakeJWT(claims),
	}
	if isEAS {
		resp["account_id"] = accID
		resp["type"] = "legacy"
	} else {
		resp["product_id"] = config.DefaultProductID
		resp["product_user_id"] = puid
		resp["environment"] = "prod"
		resp["type"] = "eos"
	}
	WriteJSON(w, http.StatusOK, resp)
}

func HandleStats(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	if strings.Contains(r.URL.Path, "/definitions/achievements") {
		WriteJSON(w, http.StatusOK, []any{})
		return
	}
	if strings.HasSuffix(r.URL.Path, "/unlock") {
		WriteJSON(w, http.StatusOK, map[string]any{"unlocked": []any{}})
		return
	}
	WriteJSON(w, http.StatusOK, map[string]any{"info": map[string]any{}})
}

func HandleKWSSettings(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	now := time.Now().UTC()
	WriteJSON(w, http.StatusOK, map[string]any{
		"response": map[string]any{
			"settings": []any{},
		},
		"meta": map[string]any{
			"requestId": profile.RandomHex(16),
			"timestamp": now.Format("2006-01-02T15:04:05.000Z"),
		},
	})
}

func HandleEulaTracking(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	path := r.URL.Path
	s.Mu.Lock()
	prof := s.Profile
	if r.Method == http.MethodPost && strings.HasSuffix(path, "/accept") {
		parts := strings.Split(path, "/")
		for i, p := range parts {
			if p == "agreements" && i+1 < len(parts) {
				s.AcceptedEulas[parts[i+1]] = time.Now().UTC()
				break
			}
		}
		s.Mu.Unlock()
		w.WriteHeader(http.StatusNoContent)
		return
	}
	acceptedCopy := make(map[string]time.Time, len(s.AcceptedEulas))
	for k, v := range s.AcceptedEulas {
		acceptedCopy[k] = v
	}
	s.Mu.Unlock()

	if strings.HasSuffix(path, "/history") {
		key := "VoiceReporting_RocketLeague"
		parts := strings.Split(path, "/")
		for i, p := range parts {
			if p == "agreements" && i+1 < len(parts) {
				key = parts[i+1]
				break
			}
		}
		ts := time.Now().UTC()
		if t, ok := acceptedCopy[key]; ok {
			ts = t
		}
		WriteJSON(w, http.StatusOK, []map[string]any{
			{
				"key":               key,
				"locale":            prof.PreferredLanguage,
				"version":           1,
				"accountId":         prof.AccountID,
				"identityId":        prof.AccountID,
				"accepted":          true,
				"responseTimestamp": ts.Format("2006-01-02T15:04:05.000Z"),
				"notes":             "",
			},
		})
		return
	}

	if strings.Contains(path, "/identities/") {
		w.WriteHeader(http.StatusNoContent)
		return
	}

	key := "epicgames_tos"
	parts := strings.Split(path, "/")
	if len(parts) > 0 {
		key = parts[len(parts)-1]
	}
	WriteJSON(w, http.StatusOK, map[string]any{
		"id":                    profile.RandomHex(12),
		"key":                   key,
		"version":               1,
		"revision":              1,
		"title":                 key,
		"body":                  "Local Nihon backend EULA placeholder.",
		"locale":                prof.PreferredLanguage,
		"createdTimestamp":      "2025-01-01T00:00:00.000Z",
		"lastModifiedTimestamp": "2025-01-01T00:00:00.000Z",
		"status":                "ACTIVE",
		"custom":                false,
		"bodyFormat":            "MD",
	})
}

func HandleEcomOffers(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	WriteJSON(w, http.StatusOK, map[string]any{
		"elements": []any{},
		"paging": map[string]any{
			"count": 0,
			"start": 0,
			"total": 0,
		},
	})
}

func HandleDataStorageAccess(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	trimmed := strings.TrimPrefix(r.URL.Path, "/datastorage/v2/access/deployment/")
	trimmed = strings.TrimSuffix(trimmed, "/")

	baseURL := "http://" + s.BoundAddr() + "/storage/"
	exp := time.Now().UTC().Add(5 * time.Minute).Format("2006-01-02T15:04:05.000Z")

	s.Mu.RLock()
	files := make([]map[string]any, 0, len(s.SavedFiles))
	for fullPath, sf := range s.SavedFiles {
		if strings.HasPrefix(fullPath, trimmed) {
			fileName := fullPath
			if idx := strings.LastIndex(fullPath, "/"); idx >= 0 {
				fileName = fullPath[idx+1:]
			}
			files = append(files, map[string]any{
				"fullPath": fullPath,
				"filePath": fileName,
				"getLink":  map[string]any{"url": baseURL + fullPath, "expiresAt": exp},
				"putLink":  map[string]any{"url": baseURL + fullPath, "expiresAt": exp},
				"metadata": map[string]any{
					"hash":         sf.Hash,
					"lastModified": sf.LastModified.UTC().Format("2006-01-02T15:04:05.000Z"),
					"size":         len(sf.Data),
				},
				"fileLocked": false,
			})
		}
	}
	s.Mu.RUnlock()

	parts := strings.Split(trimmed, "/")
	if len(parts) >= 4 && len(files) == 0 && r.URL.Query().Get("putDuration") != "" {
		fileName := parts[len(parts)-1]
		files = append(files, map[string]any{
			"fullPath":   trimmed,
			"filePath":   fileName,
			"putLink":    map[string]any{"url": baseURL + trimmed, "expiresAt": exp},
			"fileLocked": false,
		})
	}

	WriteJSON(w, http.StatusOK, map[string]any{
		"files": files,
		"throttling": map[string]any{
			"folderThrottled":    false,
			"maxFileSizeBytes":   209715200,
			"maxFolderSizeBytes": 419430400,
			"maxFileCount":       1000,
		},
	})
}

func HandleStorageBlob(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	key := strings.TrimPrefix(r.URL.Path, "/storage/")
	if r.Method == http.MethodPut {
		data, err := io.ReadAll(io.LimitReader(r.Body, 32*1024*1024))
		if err != nil {
			w.WriteHeader(http.StatusBadRequest)
			return
		}
		sum := md5.Sum(data)
		hash := hex.EncodeToString(sum[:])
		s.Mu.Lock()
		s.SavedFiles[key] = &profile.SavedFile{
			Data:         data,
			LastModified: time.Now().UTC(),
			Hash:         hash,
		}
		s.Mu.Unlock()
		w.Header().Set("ETag", "\""+hash+"\"")
		w.WriteHeader(http.StatusOK)
		return
	}

	s.Mu.RLock()
	sf, ok := s.SavedFiles[key]
	s.Mu.RUnlock()
	if !ok {
		w.WriteHeader(http.StatusNotFound)
		return
	}
	w.Header().Set("Content-Type", "application/octet-stream")
	w.Header().Set("ETag", sf.Hash)
	w.WriteHeader(http.StatusOK)
	_, _ = w.Write(sf.Data)
}

func HandleTelemetry(s *profile.Store, w http.ResponseWriter, r *http.Request) {
	if strings.Contains(r.URL.Path, "/datarouter/api/v1/public/data") && !strings.HasPrefix(r.URL.Path, "/telemetry/") {
		w.WriteHeader(http.StatusNoContent)
		return
	}
	WriteJSON(w, http.StatusOK, map[string]any{})
}
