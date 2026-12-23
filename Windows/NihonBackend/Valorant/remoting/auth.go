package remoting

import (
	"encoding/json"
	"net/http"
	"strings"
	"time"

	"nihon/backend/Valorant/routes"
	"nihon/backend/Valorant/state"
)

func (srv *Server) handleAuthHTTP(w http.ResponseWriter, r *http.Request, p string) (int, bool, bool) {
	s := srv.State
	s.Mu.RLock()
	region, locale := s.Region, s.Locale
	s.Mu.RUnlock()
	id := srv.identify(r.RemoteAddr)
	puuid, gn, tl, ver := id.puuid, id.gn, id.tl, id.ver
	accessTok, entTok := id.tokens()

	switch {
	case p == "/rso-auth/v1/authorization/userinfo":
		userInfoObj := map[string]any{
			"sub":                   puuid,
			"country":               "fra",
			"email_verified":        true,
			"phone_number_verified": false,
			"player_locale":         locale,
			"age":                   25,
			"jti":                   "nihon-userinfo",
			"ppid":                  puuid,
			"cid":                   "valorant-client",
			"scp":                   []string{"openid", "offline_access", "account", "link", "lol_region", "email", "profile"},
			"affinity":              map[string]any{"pp": "eu", "live": "eu", "pbe": "eu"},
			"dat":                   map[string]any{"r": "eu", "c": "valorant-client", "u": puuid},
			"federated_identity_details": map[string]any{
				"provider_environment": "eu1",
			},
			"acct": map[string]any{
				"type":       0,
				"state":      "ENABLED",
				"adm":        false,
				"game_name":  gn,
				"tag_line":   tl,
				"created_at": 1600000000000,
			},
			"ban": map[string]any{"restrictions": []any{}},
		}
		userInfoBytes, _ := json.Marshal(userInfoObj)
		state.WriteJSON(w, http.StatusOK, map[string]any{"userInfo": string(userInfoBytes)})
		return http.StatusOK, true, true

	case p == "/rso-auth/v1/authorization/access-token", p == "/rso-auth/v1/authorization":
		state.WriteJSON(w, http.StatusOK, map[string]any{
			"token":      accessTok,
			"expiry":     time.Now().UTC().Add(24 * time.Hour).Unix(),
			"scopes":     []string{"openid", "offline_access", "account", "link", "lol_region", "email", "profile"},
			"subject":    puuid,
			"authorized": true,
		})
		return http.StatusOK, true, true

	case p == "/rso-auth/v2/authorizations", strings.HasPrefix(p, "/rso-auth/v2/authorizations"):
		exp := time.Now().UTC().Add(24 * time.Hour).Unix()
		state.WriteJSON(w, http.StatusOK, map[string]any{
			"accessToken": map[string]any{
				"expiry": exp,
				"scopes": []string{"openid", "offline_access", "account", "link", "lol_region", "email", "profile"},
				"token":  accessTok,
			},
			"idToken": map[string]any{
				"expiry": exp,
				"token":  accessTok,
			},
			"currentAccountId":  1,
			"currentPlatformId": "EU1",
			"subject":           puuid,
			"type":              "authorized",
		})
		return http.StatusOK, true, true

	case strings.HasPrefix(p, "/rso-auth/v1/userinfo"):
		now := time.Now().UTC().Unix()
		userInfoJWT := state.MakeFakeJWT(map[string]any{
			"sub":                   puuid,
			"country":               "fra",
			"email_verified":        true,
			"phone_number_verified": false,
			"player_locale":         locale,
			"age":                   25,
			"jti":                   "nihon-userinfo",
			"ppid":                  puuid,
			"cid":                   "valorant-client",
			"scp":                   []string{"openid", "offline_access", "account", "link", "lol_region", "email", "profile"},
			"affinity":              map[string]any{"pp": "eu", "live": "eu", "pbe": "eu"},
			"dat":                   map[string]any{"r": "eu", "c": "valorant-client", "u": puuid},
			"federated_identity_details": map[string]any{
				"provider_environment": "eu1",
			},
			"acct": map[string]any{
				"type":       0,
				"state":      "ENABLED",
				"adm":        false,
				"game_name":  gn,
				"tag_line":   tl,
				"created_at": 1600000000000,
			},
			"ban": map[string]any{"restrictions": []any{}},
			"iat": now,
			"exp": now + 86400,
		})
		state.WriteJSON(w, http.StatusOK, map[string]any{"userInfo": userInfoJWT})
		return http.StatusOK, true, true

	case p == "/entitlements/v1/token":
		state.WriteJSON(w, http.StatusOK, map[string]any{
			"accessToken":  accessTok,
			"entitlements": []any{},
			"issuer":       "https://auth.riotgames.com",
			"subject":      puuid,
			"token":        entTok,
		})
		return http.StatusOK, true, true

	case strings.HasPrefix(p, "/player-affinity/product/v1/token"), strings.HasPrefix(p, "/player-affinity/product/v2/token"):
		now := time.Now().UTC().Unix()
		pasJWT := state.MakeFakeJWT(map[string]any{
			"affinities": map[string]any{"live": "eu", "pbe": "eu"},
			"sub":        puuid,
			"iss":        "https://pas.geo.si.riotgames.com",
			"iat":        now,
			"exp":        now + 86400,
		})
		state.WriteJSON(w, http.StatusOK, map[string]any{
			"token":      pasJWT,
			"affinities": map[string]any{"live": "eu", "pbe": "eu"},
		})
		return http.StatusOK, true, true

	case p == "/system/v1/builds":
		state.WriteJSON(w, http.StatusOK, map[string]any{
			"branch":               "releases/11.02",
			"patchline":            "live",
			"patchlineVisibleName": "VALORANT",
			"version":              ver,
		})
		return http.StatusOK, true, true

	case p == "/plugin-manager/v1/status":
		state.WriteJSON(w, http.StatusOK, map[string]any{"state": "PluginsInitialized"})
		return http.StatusOK, true, true

	case p == "/plugin-manager/v2/plugins":
		state.WriteJSON(w, http.StatusOK, []any{})
		return http.StatusOK, true, true

	case p == "/riotclient/v1/platform-id":
		state.WriteJSON(w, http.StatusOK, "EU1")
		return http.StatusOK, true, true

	case p == "/product-session/v1/external-sessions":
		state.WriteJSON(w, http.StatusOK, map[string]any{
			"valorant": map[string]any{
				"exitCode":   0,
				"exitReason": nil,
				"isInternal": false,
				"launchConfiguration": map[string]any{
					"arguments":        []string{"ShooterGame", "-patchline=live"},
					"executable":       "VALORANT-Win64-Shipping.exe",
					"locale":           locale,
					"voiceLocale":      locale,
					"workingDirectory": "",
				},
				"patchlineFullName": "VALORANT",
				"patchlineId":       "live",
				"phase":             "running",
				"productId":         "valorant",
				"version":           ver,
			},
		})
		return http.StatusOK, true, true

	case strings.HasPrefix(p, "/product-session/v1/external-sessions/"):
		state.WriteJSON(w, http.StatusOK, map[string]any{
			"exitCode":   0,
			"exitReason": nil,
			"isInternal": false,
			"launchConfiguration": map[string]any{
				"arguments":        []string{"ShooterGame", "-patchline=live"},
				"executable":       "VALORANT-Win64-Shipping.exe",
				"locale":           locale,
				"voiceLocale":      locale,
				"workingDirectory": "",
			},
			"patchlineFullName": "VALORANT",
			"patchlineId":       "live",
			"phase":             "running",
			"productId":         "valorant",
			"version":           ver,
		})
		return http.StatusOK, true, true

	case strings.HasPrefix(p, "/product-session/v1/heartbeat"), strings.HasPrefix(p, "/product-session/v2/heartbeat"):
		state.WriteJSON(w, http.StatusOK, map[string]any{})
		return http.StatusOK, true, true

	case p == "/riotclient/region-locale", p == "/riotclient/get_region_locale", p == "/product-metadata/v2/region-locale":
		state.WriteJSON(w, http.StatusOK, map[string]any{
			"locale":      locale,
			"region":      "EU",
			"webLanguage": "fr",
			"webRegion":   "eu",
			"country":     "FRA",
		})
		return http.StatusOK, true, true

	case p == "/riotclient/app-name":
		state.WriteJSON(w, http.StatusOK, "RiotClient")
		return http.StatusOK, true, true

	case p == "/riotclient/machine-id":
		state.WriteJSON(w, http.StatusOK, "563c6974-f8bb-4359-8bff-91f60d410cd8")
		return http.StatusOK, true, true

	case p == "/riotclient/command-line-args":
		state.WriteJSON(w, http.StatusOK, []string{})
		return http.StatusOK, true, true

	case p == "/riotclient/ux-state":
		state.WriteJSON(w, http.StatusOK, "ShowMain")
		return http.StatusOK, true, true

	case strings.HasPrefix(p, "/rnet-lifecycle/v1/"):
		state.WriteJSON(w, http.StatusOK, "Ready")
		return http.StatusOK, true, true

	case strings.HasPrefix(p, "/client-config/v2/namespace/"), strings.HasPrefix(p, "/api/v1/config/"):
		state.WriteJSON(w, http.StatusOK, routes.BuildClientConfig(region))
		return http.StatusOK, true, true

	case strings.HasPrefix(p, "/rnet-product-registry/v4/available-product-locales/"):
		state.WriteJSON(w, http.StatusOK, []string{"fr_FR", "en_US"})
		return http.StatusOK, true, true

	case strings.HasPrefix(p, "/riotclient/product-locales/"):
		state.WriteJSON(w, http.StatusOK, map[string]any{
			"availableLocales": []string{"fr_FR", "en_US"},
			"defaultLocale":    "fr_FR",
		})
		return http.StatusOK, true, true

	case p == "/eula/v1/agreement/acceptance":
		state.WriteJSON(w, http.StatusOK, "Accepted")
		return http.StatusOK, true, true

	case p == "/eula/v1/agreement/content", p == "/eula/v1/privacy-policy/content":
		state.WriteJSON(w, http.StatusOK, "Nihon VALORANT Private Server")
		return http.StatusOK, true, true

	case p == "/eula/v1/agreement":
		state.WriteJSON(w, http.StatusOK, map[string]any{
			"acceptance": "Accepted",
			"content":    "Nihon VALORANT Private Server",
			"id":         "valorant-eula",
			"version":    "1.0",
		})
		return http.StatusOK, true, true

	case p == "/eula/v1/external-legal-links":
		state.WriteJSON(w, http.StatusOK, []any{})
		return http.StatusOK, true, true

	case p == "/player-account/aliases/v1/active", p == "/aliases/v1/active", p == "/aliases/v1/aliases/active":
		state.WriteJSON(w, http.StatusOK, map[string]any{
			"active":           true,
			"created_datetime": 1600000000000,
			"game_name":        gn,
			"tag_line":         tl,
			"summoner":         false,
		})
		return http.StatusOK, true, true

	case p == "/player-account/aliases/v1/aliases":
		if r.Method == http.MethodPost || r.Method == http.MethodPut {
			var body map[string]any
			if json.NewDecoder(r.Body).Decode(&body) == nil {
				newGN, _ := body["game_name"].(string)
				if newGN == "" {
					newGN, _ = body["gameName"].(string)
				}
				newTL, _ := body["tag_line"].(string)
				if newTL == "" {
					newTL, _ = body["tagLine"].(string)
				}
				if newGN != "" {
					s.SetProfile(newGN, newTL, "")
					gn = newGN
					if newTL != "" {
						tl = newTL
					}
				}
			}
			state.WriteJSON(w, http.StatusOK, map[string]any{
				"alias": map[string]any{
					"game_name": gn, "tag_line": tl,
					"gameName": gn, "tagLine": tl, "summoner": false,
				},
				"errorCode": "", "errorMessage": "", "isSuccess": true, "is_success": true,
			})
			return http.StatusOK, true, true
		}
		state.WriteJSON(w, http.StatusOK, []map[string]any{
			{"active": true, "created_datetime": 1600000000000, "game_name": gn, "tag_line": tl},
		})
		return http.StatusOK, true, true

	case p == "/player-account/aliases/v1/validity":
		state.WriteJSON(w, http.StatusOK, map[string]any{"isSuccess": true, "is_success": true, "errorCode": "", "valid": true})
		return http.StatusOK, true, true

	case p == "/player-account/aliases/v1/generate-tagline":
		state.WriteJSON(w, http.StatusOK, map[string]any{"tagLine": tl, "tag_line": tl, "isSuccess": true, "is_success": true, "errorCode": ""})
		return http.StatusOK, true, true

	case p == "/player-account/aliases/v1/required":
		state.WriteJSON(w, http.StatusOK, map[string]any{"isAliasChangeRequired": false, "isAliasMissing": false, "isSuccess": true, "errorCode": "", "required": false})
		return http.StatusOK, true, true

	case p == "/player-account/aliases/v1/eligibility":
		state.WriteJSON(w, http.StatusOK, map[string]any{"isEligible": true, "is_eligible": true, "eligible": true, "isSuccess": true, "errorCode": "", "errorMessage": "", "nextChangeTime": 0, "cooldown": 0})
		return http.StatusOK, true, true

	case strings.HasPrefix(p, "/player-account/vng/v1/web-url/"):
		state.WriteJSON(w, http.StatusOK, map[string]any{"webUrl": "", "url": ""})
		return http.StatusOK, true, true

	case p == "/product-integration/v1/app-update/status":
		state.WriteJSON(w, http.StatusOK, map[string]any{"updateAvailable": false, "updateRequired": false})
		return http.StatusOK, true, true
	}
	return 0, false, false
}
