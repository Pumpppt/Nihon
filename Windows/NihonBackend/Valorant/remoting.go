package valorant

import (
	"bufio"
	"crypto/rand"
	"crypto/rsa"
	"crypto/sha1"
	"crypto/tls"
	"crypto/x509"
	"crypto/x509/pkix"
	"encoding/base64"
	"encoding/binary"
	"encoding/json"
	"encoding/pem"
	"fmt"
	"io"
	"math/big"
	"net"
	"net/http"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"time"
)

const wsMagicGUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"

func loadOrCreateLocalCA() (*x509.Certificate, *rsa.PrivateKey, []byte, string, error) {
	baseDir := os.Getenv("LOCALAPPDATA")
	if baseDir == "" {
		baseDir = os.TempDir()
	}
	caDir := filepath.Join(baseDir, "Nihon")
	_ = os.MkdirAll(caDir, 0o755)
	certPath := filepath.Join(caDir, "nihon-local-ca.crt")
	keyPath := filepath.Join(caDir, "nihon-local-ca.key")

	if certPEM, err := os.ReadFile(certPath); err == nil {
		if keyPEM, err := os.ReadFile(keyPath); err == nil {
			cb, _ := pem.Decode(certPEM)
			kb, _ := pem.Decode(keyPEM)
			if cb != nil && kb != nil {
				caCert, err1 := x509.ParseCertificate(cb.Bytes)
				caKey, err2 := x509.ParsePKCS1PrivateKey(kb.Bytes)
				if err1 == nil && err2 == nil && time.Now().Before(caCert.NotAfter) {
					return caCert, caKey, cb.Bytes, certPath, nil
				}
			}
		}
	}

	caKey, err := rsa.GenerateKey(rand.Reader, 2048)
	if err != nil {
		return nil, nil, nil, "", err
	}
	serial, _ := rand.Int(rand.Reader, new(big.Int).Lsh(big.NewInt(1), 128))
	caTmpl := &x509.Certificate{
		SerialNumber:          serial,
		Subject:               pkix.Name{CommonName: "Nihon Local Dev CA", Organization: []string{"Nihon"}},
		NotBefore:             time.Now().Add(-24 * time.Hour),
		NotAfter:              time.Now().Add(10 * 365 * 24 * time.Hour),
		KeyUsage:              x509.KeyUsageCertSign | x509.KeyUsageCRLSign | x509.KeyUsageDigitalSignature,
		BasicConstraintsValid: true,
		IsCA:                  true,
	}
	caDER, err := x509.CreateCertificate(rand.Reader, caTmpl, caTmpl, &caKey.PublicKey, caKey)
	if err != nil {
		return nil, nil, nil, "", err
	}
	caCert, err := x509.ParseCertificate(caDER)
	if err != nil {
		return nil, nil, nil, "", err
	}
	_ = os.WriteFile(certPath, pem.EncodeToMemory(&pem.Block{Type: "CERTIFICATE", Bytes: caDER}), 0o644)
	_ = os.WriteFile(keyPath, pem.EncodeToMemory(&pem.Block{Type: "RSA PRIVATE KEY", Bytes: x509.MarshalPKCS1PrivateKey(caKey)}), 0o600)
	return caCert, caKey, caDER, certPath, nil
}

func makeSelfSignedLocalCert() (tls.Certificate, string, error) {
	caCert, caKey, caDER, caPath, err := loadOrCreateLocalCA()
	if err != nil {
		return tls.Certificate{}, "", err
	}
	key, err := rsa.GenerateKey(rand.Reader, 2048)
	if err != nil {
		return tls.Certificate{}, "", err
	}
	serial, _ := rand.Int(rand.Reader, new(big.Int).Lsh(big.NewInt(1), 128))
	tmpl := &x509.Certificate{
		SerialNumber: serial,
		Subject:      pkix.Name{CommonName: "127.0.0.1", Organization: []string{"Nihon"}},
		NotBefore:    time.Now().Add(-24 * time.Hour),
		NotAfter:     time.Now().Add(365 * 24 * time.Hour),
		KeyUsage:     x509.KeyUsageDigitalSignature | x509.KeyUsageKeyEncipherment,
		ExtKeyUsage:  []x509.ExtKeyUsage{x509.ExtKeyUsageServerAuth},
		IPAddresses:  []net.IP{net.ParseIP("127.0.0.1")},
		DNSNames:     []string{"localhost"},
	}
	der, err := x509.CreateCertificate(rand.Reader, tmpl, caCert, &key.PublicKey, caKey)
	if err != nil {
		return tls.Certificate{}, "", err
	}
	return tls.Certificate{
		Certificate: [][]byte{der, caDER},
		PrivateKey:  key,
	}, caPath, nil
}

type peekConn struct {
	net.Conn
	r *bufio.Reader
}

func (c *peekConn) Read(p []byte) (int, error) {
	return c.r.Read(p)
}

type autoTLSListener struct {
	net.Listener
	tlsCfg *tls.Config
}

func (l *autoTLSListener) Accept() (net.Conn, error) {
	raw, err := l.Listener.Accept()
	if err != nil {
		return nil, err
	}
	br := bufio.NewReader(raw)
	b, err := br.Peek(1)
	pc := &peekConn{Conn: raw, r: br}
	if err == nil && len(b) == 1 && b[0] == 0x16 {
		return tls.Server(pc, l.tlsCfg), nil
	}
	return pc, nil
}

func (b *Backend) StartRemotingServer(port int, onLog func(url string, status int, found bool)) (int, error) {
	cert, caPath, err := makeSelfSignedLocalCert()
	if err != nil {
		return -1, err
	}
	if caPath != "" {
		fmt.Printf("[VALORANT] Local CA cert: %s\n", caPath)
	}
	rawLn, err := net.Listen("tcp", fmt.Sprintf("127.0.0.1:%d", port))
	if err != nil {
		return -1, err
	}
	tlsCfg := &tls.Config{
		Certificates: []tls.Certificate{cert},
		MinVersion:   tls.VersionTLS12,
		MaxVersion:   tls.VersionTLS12,
		CipherSuites: []uint16{
			tls.TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256,
			tls.TLS_ECDHE_RSA_WITH_AES_256_GCM_SHA384,
			tls.TLS_ECDHE_RSA_WITH_AES_128_CBC_SHA,
			tls.TLS_ECDHE_RSA_WITH_AES_256_CBC_SHA,
			tls.TLS_RSA_WITH_AES_128_GCM_SHA256,
			tls.TLS_RSA_WITH_AES_256_GCM_SHA384,
			tls.TLS_RSA_WITH_AES_128_CBC_SHA,
			tls.TLS_RSA_WITH_AES_256_CBC_SHA,
		},
		NextProtos: []string{"http/1.1"},
	}
	ln := &autoTLSListener{Listener: rawLn, tlsCfg: tlsCfg}
	if err != nil {
		return -1, err
	}

	srv := &http.Server{
		Handler: http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
			if strings.EqualFold(r.Header.Get("Upgrade"), "websocket") {
				if onLog != nil {
					onLog("wss://127.0.0.1"+r.URL.RequestURI(), http.StatusSwitchingProtocols, true)
				}
				b.handleWAMPWebSocket(w, r, onLog)
				return
			}
			status, handled := b.handleRemotingHTTP(w, r)
			if onLog != nil {
				onLog("remoting:"+r.URL.RequestURI(), status, handled)
			}
		}),
		ReadHeaderTimeout: 10 * time.Second,
	}

	go func() {
		_ = srv.Serve(ln)
	}()

	return ln.Addr().(*net.TCPAddr).Port, nil
}

func (b *Backend) handleRemotingHTTP(w http.ResponseWriter, r *http.Request) (int, bool) {
	p := r.URL.Path
	s := b.State
	s.Mu.RLock()
	puuid := s.PUUID
	gn := s.GameName
	tl := s.TagLine
	region := s.Region
	locale := s.Locale
	accessTok := s.AccessToken()
	entTok := s.EntitlementsToken()
	s.Mu.RUnlock()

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
			"acct": map[string]any{
				"type":       0,
				"state":      "ENABLED",
				"adm":        false,
				"game_name":  gn,
				"tag_line":   tl,
				"created_at": 1600000000000,
			},
			"ban": map[string]any{
				"restrictions": []any{},
			},
		}
		userInfoBytes, _ := json.Marshal(userInfoObj)
		WriteJSON(w, http.StatusOK, map[string]any{
			"userInfo": string(userInfoBytes),
		})
		return http.StatusOK, true

	case p == "/rso-auth/v1/authorization/access-token", p == "/rso-auth/v1/authorization":
		WriteJSON(w, http.StatusOK, map[string]any{
			"token":      accessTok,
			"expiry":     time.Now().UTC().Add(24 * time.Hour).Unix(),
			"scopes":     []string{"openid", "offline_access", "account", "link", "lol_region", "email", "profile"},
			"subject":    puuid,
			"authorized": true,
		})
		return http.StatusOK, true

	case p == "/rso-auth/v2/authorizations":
		WriteJSON(w, http.StatusOK, map[string]any{
			"currentAccountId":   puuid,
			"currentPlatformId":  "EUW1",
			"subject":            puuid,
		})
		return http.StatusOK, true

	case p == "/entitlements/v1/token":
		WriteJSON(w, http.StatusOK, map[string]any{
			"accessToken":  accessTok,
			"entitlements": []any{},
			"issuer":       "https://auth.riotgames.com",
			"subject":      puuid,
			"token":        entTok,
		})
		return http.StatusOK, true

	case p == "/chat/v1/session":
		WriteJSON(w, http.StatusOK, map[string]any{
			"federated": true,
			"game_name": gn,
			"game_tag":  tl,
			"loaded":    true,
			"name":      gn,
			"pid":       puuid + "@eu1.pvp.net",
			"puuid":     puuid,
			"region":    "eu1",
			"resource":  "RC-NIHON",
			"state":     "connected",
		})
		return http.StatusOK, true

	case p == "/chat/v1/session/state", p == "/chat/v2/session/state":
		WriteJSON(w, http.StatusOK, map[string]any{
			"state":     "connected",
			"connected": true,
		})
		return http.StatusOK, true

	case p == "/chat/v1/session/platform", p == "/chat/v2/session/platform":
		WriteJSON(w, http.StatusOK, map[string]any{
			"platform": "PC",
		})
		return http.StatusOK, true

	case p == "/chat/v2/me", p == "/chat/v3/me":
		WriteJSON(w, http.StatusOK, map[string]any{
			"availability": "chat",
			"game_name":    gn,
			"game_tag":     tl,
			"name":         gn,
			"pid":          puuid + "@eu1.pvp.net",
			"product":      "valorant",
			"puuid":        puuid,
			"region":       "eu1",
			"state":        "chat",
		})
		return http.StatusOK, true

	case p == "/chat/v4/friends", p == "/chat/v3/friends":
		WriteJSON(w, http.StatusOK, map[string]any{"friends": []any{}})
		return http.StatusOK, true

	case p == "/chat/v4/presences":
		WriteJSON(w, http.StatusOK, map[string]any{"presences": []any{}})
		return http.StatusOK, true

	case p == "/chat/v3/blocked", p == "/chat/v4/blocked":
		WriteJSON(w, http.StatusOK, map[string]any{"blocked": []any{}})
		return http.StatusOK, true

	case p == "/chat/v3/friendrequests", p == "/chat/v2/friendrequests", p == "/chat/v4/friendrequests":
		WriteJSON(w, http.StatusOK, map[string]any{"requests": []any{}})
		return http.StatusOK, true

	case strings.HasPrefix(p, "/chat/v6/conversations"), strings.HasPrefix(p, "/chat/v4/conversations"), strings.HasPrefix(p, "/chat/v3/conversations"):
		WriteJSON(w, http.StatusOK, map[string]any{"conversations": []any{}, "messages": []any{}})
		return http.StatusOK, true

	case strings.HasPrefix(p, "/chat/v5/participants"):
		WriteJSON(w, http.StatusOK, map[string]any{"participants": []any{}})
		return http.StatusOK, true

	case strings.HasPrefix(p, "/chat/v6/messages"), strings.HasPrefix(p, "/chat/v5/messages"):
		WriteJSON(w, http.StatusOK, map[string]any{"messages": []any{}})
		return http.StatusOK, true

	case p == "/chat/v1/settings", p == "/chat/v1/device-settings":
		WriteJSON(w, http.StatusOK, map[string]any{})
		return http.StatusOK, true

	case p == "/system/v1/builds":
		WriteJSON(w, http.StatusOK, map[string]any{
			"branch":               "releases/01.00",
			"patchline":            "live",
			"patchlineVisibleName": "VALORANT",
			"version":              s.Version,
		})
		return http.StatusOK, true

	case p == "/plugin-manager/v1/status":
		WriteJSON(w, http.StatusOK, map[string]any{
			"state": "PluginsInitialized",
		})
		return http.StatusOK, true

	case p == "/plugin-manager/v2/plugins":
		WriteJSON(w, http.StatusOK, []any{})
		return http.StatusOK, true

	case p == "/riotclient/v1/platform-id":
		WriteJSON(w, http.StatusOK, "EU1")
		return http.StatusOK, true

	case p == "/product-session/v1/external-sessions":
		WriteJSON(w, http.StatusOK, map[string]any{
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
				"version":           s.Version,
			},
		})
		return http.StatusOK, true

	case strings.HasPrefix(p, "/product-session/v1/external-sessions/"):
		WriteJSON(w, http.StatusOK, map[string]any{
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
			"version":           s.Version,
		})
		return http.StatusOK, true

	case strings.HasPrefix(p, "/product-session/v1/heartbeat"):
		WriteJSON(w, http.StatusOK, map[string]any{})
		return http.StatusOK, true

	case p == "/riotclient/region-locale", p == "/riotclient/get_region_locale", p == "/product-metadata/v2/region-locale":
		WriteJSON(w, http.StatusOK, map[string]any{
			"locale":             locale,
			"region":             "EU",
			"webLanguage":        "fr",
			"webRegion":          "eu",
			"country":            "FRA",
		})
		return http.StatusOK, true

	case p == "/riotclient/app-name":
		WriteJSON(w, http.StatusOK, "RiotClient")
		return http.StatusOK, true

	case p == "/riotclient/machine-id":
		WriteJSON(w, http.StatusOK, "563c6974-f8bb-4359-8bff-91f60d410cd8")
		return http.StatusOK, true

	case p == "/riotclient/command-line-args":
		WriteJSON(w, http.StatusOK, []string{})
		return http.StatusOK, true

	case p == "/riotclient/ux-state":
		WriteJSON(w, http.StatusOK, "ShowMain")
		return http.StatusOK, true

	case strings.HasPrefix(p, "/rnet-lifecycle/v1/"):
		WriteJSON(w, http.StatusOK, "Ready")
		return http.StatusOK, true

	case strings.HasPrefix(p, "/client-config/v2/namespace/"), strings.HasPrefix(p, "/api/v1/config/"):
		WriteJSON(w, http.StatusOK, b.buildClientConfig(region))
		return http.StatusOK, true

	case p == "/player-account/aliases/v1/active", p == "/aliases/v1/active", p == "/aliases/v1/aliases/active":
		WriteJSON(w, http.StatusOK, map[string]any{
			"active":           true,
			"created_datetime": 1600000000000,
			"game_name":        gn,
			"tag_line":         tl,
			"summoner":         false,
		})
		return http.StatusOK, true

	case strings.HasPrefix(p, "/rso-auth/v2/authorizations"):
		exp := time.Now().UTC().Add(24 * time.Hour).Unix()
		WriteJSON(w, http.StatusOK, map[string]any{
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
		return http.StatusOK, true

	case strings.HasPrefix(p, "/rso-auth/v1/userinfo"):
		now := time.Now().UTC().Unix()
		userInfoJWT := MakeFakeJWT(map[string]any{
			"sub":                   puuid,
			"country":               "fra",
			"email_verified":        true,
			"phone_number_verified": false,
			"player_locale":         locale,
			"age":                   25,
			"jti":                   "nihon-userinfo",
			"acct": map[string]any{
				"type":       0,
				"state":      "ENABLED",
				"adm":        false,
				"game_name":  gn,
				"tag_line":   tl,
				"created_at": 1600000000000,
			},
			"ban": map[string]any{
				"restrictions": []any{},
			},
			"iat": now,
			"exp": now + 86400,
		})
		WriteJSON(w, http.StatusOK, map[string]any{
			"userInfo": userInfoJWT,
		})
		return http.StatusOK, true

	case strings.HasPrefix(p, "/player-affinity/product/v1/token"), strings.HasPrefix(p, "/player-affinity/product/v2/token"):
		now := time.Now().UTC().Unix()
		pasJWT := MakeFakeJWT(map[string]any{
			"affinities": map[string]any{
				"live": "eu",
				"pbe":  "eu",
			},
			"sub": puuid,
			"iss": "https://pas.geo.si.riotgames.com",
			"iat": now,
			"exp": now + 86400,
		})
		WriteJSON(w, http.StatusOK, map[string]any{
			"token": pasJWT,
			"affinities": map[string]any{
				"live": "eu",
				"pbe":  "eu",
			},
		})
		return http.StatusOK, true

	case strings.HasPrefix(p, "/rnet-product-registry/v4/available-product-locales/"):
		WriteJSON(w, http.StatusOK, []string{"fr_FR", "en_US"})
		return http.StatusOK, true

	case strings.HasPrefix(p, "/riotclient/product-locales/"):
		WriteJSON(w, http.StatusOK, map[string]any{
			"availableLocales": []string{"fr_FR", "en_US"},
			"defaultLocale":    "fr_FR",
		})
		return http.StatusOK, true

	case p == "/eula/v1/agreement/acceptance":
		WriteJSON(w, http.StatusOK, "Accepted")
		return http.StatusOK, true

	case p == "/eula/v1/agreement/content", p == "/eula/v1/privacy-policy/content":
		WriteJSON(w, http.StatusOK, "Nihon VALORANT Private Server")
		return http.StatusOK, true

	case p == "/eula/v1/agreement":
		WriteJSON(w, http.StatusOK, map[string]any{
			"acceptance": "Accepted",
			"content":    "Nihon VALORANT Private Server",
			"id":         "valorant-eula",
			"version":    "1.0",
		})
		return http.StatusOK, true

	case p == "/eula/v1/external-legal-links":
		WriteJSON(w, http.StatusOK, []any{})
		return http.StatusOK, true

	case strings.HasPrefix(p, "/player-preferences/v1/data-json/"):
		if r.Method == http.MethodPut || r.Method == http.MethodPost {
			WriteJSON(w, http.StatusOK, map[string]any{
				"data":     map[string]any{},
				"modified": time.Now().UTC().UnixMilli(),
				"type":     "RoamingSet",
			})
			return http.StatusOK, true
		}
		WriteJSON(w, http.StatusOK, map[string]any{
			"data": map[string]any{
				"roamingSetttingsVersion": 13,
				"floatSettings":           []any{},
				"intSettings":             []any{},
				"boolSettings":            []any{},
				"stringSettings":          []any{},
				"actionMappings":          []any{},
				"axisMappings":            []any{},
				"settingsProfiles":        []any{},
			},
			"modified": time.Now().UTC().UnixMilli(),
			"type":     "RoamingSet",
		})
		return http.StatusOK, true

	case strings.HasPrefix(p, "/player-account/vng/v1/web-url/"):
		WriteJSON(w, http.StatusOK, map[string]any{"webUrl": "", "url": ""})
		return http.StatusOK, true

	case p == "/player-account/aliases/v1/aliases":
		if r.Method == http.MethodPost || r.Method == http.MethodPut {
			var body map[string]any
			if json.NewDecoder(r.Body).Decode(&body) == nil {
				newGN := ""
				newTL := ""
				if v, ok := body["game_name"].(string); ok && v != "" {
					newGN = v
				} else if v, ok := body["gameName"].(string); ok && v != "" {
					newGN = v
				}
				if v, ok := body["tag_line"].(string); ok && v != "" {
					newTL = v
				} else if v, ok := body["tagLine"].(string); ok && v != "" {
					newTL = v
				}
				if newGN != "" {
					s.Mu.Lock()
					s.GameName = newGN
					if newTL != "" {
						s.TagLine = newTL
					}
					gn = s.GameName
					tl = s.TagLine
					s.Mu.Unlock()
				}
			}
			WriteJSON(w, http.StatusOK, map[string]any{
				"alias": map[string]any{
					"game_name": gn,
					"tag_line":  tl,
					"gameName":  gn,
					"tagLine":   tl,
					"summoner":  false,
				},
				"errorCode":    "",
				"errorMessage": "",
				"isSuccess":    true,
				"is_success":   true,
			})
			return http.StatusOK, true
		}
		WriteJSON(w, http.StatusOK, []map[string]any{
			{
				"active":           true,
				"created_datetime": 1600000000000,
				"game_name":        gn,
				"tag_line":         tl,
			},
		})
		return http.StatusOK, true

	case p == "/player-account/aliases/v1/validity":
		WriteJSON(w, http.StatusOK, map[string]any{
			"isSuccess":  true,
			"is_success": true,
			"errorCode":  "",
			"valid":      true,
		})
		return http.StatusOK, true

	case p == "/player-account/aliases/v1/generate-tagline":
		WriteJSON(w, http.StatusOK, map[string]any{
			"tagLine":    tl,
			"tag_line":   tl,
			"isSuccess":  true,
			"is_success": true,
			"errorCode":  "",
		})
		return http.StatusOK, true

	case p == "/player-account/aliases/v1/required":
		WriteJSON(w, http.StatusOK, map[string]any{
			"isAliasChangeRequired":    false,
			"isAliasMissing":           false,
			"is_alias_change_required": false,
			"is_alias_missing":         false,
			"isSuccess":                true,
			"errorCode":                "",
			"required":                 false,
		})
		return http.StatusOK, true

	case p == "/player-account/aliases/v1/eligibility":
		WriteJSON(w, http.StatusOK, map[string]any{
			"isEligible":     true,
			"is_eligible":    true,
			"eligible":       true,
			"isSuccess":      true,
			"errorCode":      "",
			"errorMessage":   "",
			"nextChangeTime": 0,
			"cooldown":       0,
		})
		return http.StatusOK, true

	case p == "/product-integration/v1/app-update/status":
		WriteJSON(w, http.StatusOK, map[string]any{
			"updateAvailable": false,
			"updateRequired":  false,
		})
		return http.StatusOK, true

	case p == "/riot-messaging-service/v1/out-of-sync", strings.HasPrefix(p, "/riot-messaging-service/v1/message/"):
		w.WriteHeader(http.StatusNotFound)
		return http.StatusNotFound, true

	case p == "/riot-messaging-service/v1/state":
		WriteJSON(w, http.StatusOK, map[string]any{"state": "CONNECTED"})
		return http.StatusOK, true

	case p == "/riot-messaging-service/v1/session":
		WriteJSON(w, http.StatusOK, map[string]any{
			"state":   "CONNECTED",
			"token":   accessTok,
			"subject": puuid,
		})
		return http.StatusOK, true

	case p == "/riot-messaging-service/v1/entitlements":
		WriteJSON(w, http.StatusOK, map[string]any{"token": entTok})
		return http.StatusOK, true

	case strings.HasPrefix(p, "/anti-addiction/"):
		WriteJSON(w, http.StatusOK, map[string]any{
			"policyType":       "playTime",
			"localizationKey":  "",
			"localizationArgs": map[string]any{},
			"isActive":         false,
		})
		return http.StatusOK, true

	case p == "/process-control/v1/process":
		WriteJSON(w, http.StatusOK, map[string]any{"status": "Running"})
		return http.StatusOK, true

	case strings.HasPrefix(p, "/process-control/"), strings.HasPrefix(p, "/telemetry/"),
		strings.HasPrefix(p, "/age-restriction/"),
		strings.HasPrefix(p, "/app-command/"):
		WriteJSON(w, http.StatusOK, map[string]any{"status": "ok"})
		return http.StatusOK, true

	case strings.HasPrefix(p, "/riot-status/"):
		WriteJSON(w, http.StatusOK, map[string]any{
			"maintenances": []any{},
			"incidents":    []any{},
		})
		return http.StatusOK, true

	case strings.HasPrefix(p, "/voice-chat/"):
		if strings.Contains(p, "/sessions") || strings.Contains(p, "/devices") {
			WriteJSON(w, http.StatusOK, []any{})
			return http.StatusOK, true
		}
		WriteJSON(w, http.StatusOK, map[string]any{})
		return http.StatusOK, true

	case p == "/help", p == "/swagger/v3/openapi.json":
		WriteJSON(w, http.StatusOK, map[string]any{"events": map[string]any{}, "functions": map[string]any{}, "types": map[string]any{}})
		return http.StatusOK, true

	default:
		if _, _, ok := b.RouteHTTP(w, r); ok {
			return http.StatusOK, true
		}
		WriteJSON(w, http.StatusOK, map[string]any{})
		return http.StatusOK, false
	}
}

func (b *Backend) handleWAMPWebSocket(w http.ResponseWriter, r *http.Request, onLog func(url string, status int, found bool)) {
	key := r.Header.Get("Sec-WebSocket-Key")
	if key == "" {
		http.Error(w, "missing key", http.StatusBadRequest)
		return
	}
	hj, ok := w.(http.Hijacker)
	if !ok {
		http.Error(w, "no hijack", http.StatusInternalServerError)
		return
	}
	conn, rw, err := hj.Hijack()
	if err != nil {
		return
	}
	defer conn.Close()

	h := sha1.Sum([]byte(key + wsMagicGUID))
	accept := base64.StdEncoding.EncodeToString(h[:])

	proto := r.Header.Get("Sec-WebSocket-Protocol")
	resp := "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: " + accept + "\r\n"
	if proto != "" {
		firstProto := strings.TrimSpace(strings.Split(proto, ",")[0])
		resp += "Sec-WebSocket-Protocol: " + firstProto + "\r\n"
	}
	resp += "\r\n"
	_, _ = rw.WriteString(resp)
	_ = rw.Flush()

	var writeMu sync.Mutex
	sendText := func(msg []byte) {
		writeMu.Lock()
		_ = writeWAMPFrame(rw.Writer, 0x1, msg)
		_ = rw.Flush()
		writeMu.Unlock()
	}

	go func() {
		ticker := time.NewTicker(25 * time.Second)
		defer ticker.Stop()
		for range ticker.C {
			writeMu.Lock()
			err := writeWAMPFrame(rw.Writer, 0x9, nil)
			if err == nil {
				err = rw.Flush()
			}
			writeMu.Unlock()
			if err != nil {
				return
			}
		}
	}()

	for {
		op, payload, err := readWAMPFrame(rw.Reader)
		if err != nil {
			return
		}
		switch op {
		case 0x8:
			writeMu.Lock()
			_ = writeWAMPFrame(rw.Writer, 0x8, nil)
			_ = rw.Flush()
			writeMu.Unlock()
			return
		case 0x9:
			writeMu.Lock()
			_ = writeWAMPFrame(rw.Writer, 0xA, payload)
			_ = rw.Flush()
			writeMu.Unlock()
		case 0x1:
			if onLog != nil {
				onLog("wamp<< "+string(payload), http.StatusOK, true)
			}
			var arr []any
			if json.Unmarshal(payload, &arr) == nil && len(arr) >= 2 {
				if code, ok := arr[0].(float64); ok && int(code) == 5 {
					evt, _ := json.Marshal([]any{
						8,
						"OnJsonApiEvent",
						map[string]any{
							"data":      map[string]any{"state": "connected"},
							"eventType": "Update",
							"uri":       "/chat/v1/session/state",
						},
					})
					sendText(evt)
				}
			}
		}
	}
}

func readWAMPFrame(r *bufio.Reader) (byte, []byte, error) {
	hdr := make([]byte, 2)
	if _, err := io.ReadFull(r, hdr); err != nil {
		return 0, nil, err
	}
	op := hdr[0] & 0x0F
	masked := (hdr[1] & 0x80) != 0
	length := uint64(hdr[1] & 0x7F)
	switch length {
	case 126:
		ext := make([]byte, 2)
		if _, err := io.ReadFull(r, ext); err != nil {
			return 0, nil, err
		}
		length = uint64(binary.BigEndian.Uint16(ext))
	case 127:
		ext := make([]byte, 8)
		if _, err := io.ReadFull(r, ext); err != nil {
			return 0, nil, err
		}
		length = binary.BigEndian.Uint64(ext)
	}
	if length > 8*1024*1024 {
		return 0, nil, io.ErrShortBuffer
	}
	var mask [4]byte
	if masked {
		if _, err := io.ReadFull(r, mask[:]); err != nil {
			return 0, nil, err
		}
	}
	payload := make([]byte, length)
	if _, err := io.ReadFull(r, payload); err != nil {
		return 0, nil, err
	}
	if masked {
		for i := range payload {
			payload[i] ^= mask[i%4]
		}
	}
	return op, payload, nil
}

func writeWAMPFrame(w io.Writer, op byte, payload []byte) error {
	var hdr []byte
	n := len(payload)
	if n < 126 {
		hdr = []byte{0x80 | op, byte(n)}
	} else if n < 65536 {
		hdr = []byte{0x80 | op, 126, byte(n >> 8), byte(n)}
	} else {
		hdr = make([]byte, 10)
		hdr[0] = 0x80 | op
		hdr[1] = 127
		binary.BigEndian.PutUint64(hdr[2:], uint64(n))
	}
	if _, err := w.Write(hdr); err != nil {
		return err
	}
	if n > 0 {
		_, err := w.Write(payload)
		return err
	}
	return nil
}
