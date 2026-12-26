package main

import (
	"bytes"
	"context"
	_ "embed"
	"encoding/json"
	"flag"
	"fmt"
	"io"
	"net"
	"net/http"
	"os"
	"os/signal"
	"strings"
	"sync"
	"syscall"
	"time"
	"unsafe"

	fortnite "nihon/backend/Fortnite"
	projectplaytime "nihon/backend/ProjectPlaytime"
	rocketleague "nihon/backend/RocketLeague"
	rlprofile "nihon/backend/RocketLeague/profile"
	rlresp "nihon/backend/RocketLeague/responses"
	valorant "nihon/backend/Valorant"
)

//go:embed assets/dashboard.html
var dashboardHTML []byte

//go:embed assets/nihon.png
var nihonLogoPNG []byte

//go:embed assets/fortnite.png
var fortniteIconPNG []byte

//go:embed assets/rocketleague.png
var rocketLeagueIconPNG []byte

//go:embed assets/playtime.ico
var playtimeIconICO []byte

//go:embed assets/nihon_image.png
var nihonNewsPNG []byte

const (
	ansiReset  = "\x1b[0m"
	ansiPink   = "\x1b[38;5;212m"
	ansiYellow = "\x1b[38;5;226m"
	ansiRed    = "\x1b[38;5;196m"
	ansiViolet = "\x1b[38;5;141m"
	ansiGreen  = "\x1b[38;5;114m"
	ansiCyan   = "\x1b[38;5;117m"
)

var (
	serverMu        sync.Mutex
	server          *http.Server
	rl              = rocketleague.NewBackend()
	fn              = fortnite.NewBackend()
	val             = valorant.NewBackend()
	ppt             = projectplaytime.NewBackend()
	loggedClientsMu sync.Mutex
	loggedClients   = map[string]bool{}
)

func enableWindowsANSI() {
	kernel32 := syscall.NewLazyDLL("kernel32.dll")
	getStdHandle := kernel32.NewProc("GetStdHandle")
	getConsoleMode := kernel32.NewProc("GetConsoleMode")
	setConsoleMode := kernel32.NewProc("SetConsoleMode")

	const stdOutputHandle = ^uintptr(10)
	const enableVT = 0x0004

	h, _, _ := getStdHandle.Call(stdOutputHandle)
	if h == 0 || h == ^uintptr(0) {
		return
	}
	var mode uint32
	if r, _, _ := getConsoleMode.Call(h, uintptr(unsafe.Pointer(&mode))); r != 0 {
		_, _, _ = setConsoleMode.Call(h, uintptr(mode|enableVT))
	}
}

func detectGameFromRequest(r *http.Request) string {
	ua := r.Header.Get("User-Agent")
	lowUA := strings.ToLower(ua)
	switch {
	case strings.Contains(lowUA, "rocketleague") || strings.Contains(lowUA, "rocket league"):
		return "RocketLeague"
	case strings.Contains(lowUA, "fortnite"):
		return "Fortnite"
	case strings.HasPrefix(r.URL.Path, "/fortnite/"):
		return "Fortnite"
	default:
		return "RocketLeague"
	}
}

func logRequestLine(method, url string, status int, found bool) {
	color := ansiPink
	hex := "pink"
	if !found {
		color = ansiYellow
		hex = "yellow"
	} else if status >= 400 && status != http.StatusNotFound {
		color = ansiRed
		hex = "red"
	}
	if method == "" {
		method = "HTTP"
	}
	ts := time.Now().Format("2006-01-02 15:04:05")
	line := fmt.Sprintf("[%s] %s %s", ts, method, url)
	fmt.Printf("[Log] %s%s%s\n", color, line, ansiReset)
	rl.Store.AddConsoleLine(
		rlprofile.ConsoleSegment{Text: "[Log] "},
		rlprofile.ConsoleSegment{Text: line, Color: hex},
	)
}

func logClientConnected(playerName, game string) {
	if playerName == "" {
		playerName = "NihonPlayer"
	}
	key := game + ":" + playerName
	loggedClientsMu.Lock()
	already := loggedClients[key]
	loggedClients[key] = true
	loggedClientsMu.Unlock()
	if already {
		return
	}
	fmt.Printf("%s[CLIENT]%s A client connected as '%s' on %s\n", ansiViolet, ansiReset, playerName, game)
	rl.Store.AddConsoleLine(
		rlprofile.ConsoleSegment{Text: "[CLIENT]", Color: "violet"},
		rlprofile.ConsoleSegment{Text: fmt.Sprintf(" A client connected as '%s' on %s", playerName, game)},
	)
}

type responseRecorder struct {
	http.ResponseWriter
	status int
	body   bytes.Buffer
}

func (rw *responseRecorder) WriteHeader(code int) {
	rw.status = code
	rw.ResponseWriter.WriteHeader(code)
}

func (rw *responseRecorder) Write(p []byte) (int, error) {
	if rw.status == 0 {
		rw.status = http.StatusOK
	}
	if rw.body.Len() < 2048 {
		remain := 2048 - rw.body.Len()
		if len(p) < remain {
			rw.body.Write(p)
		} else {
			rw.body.Write(p[:remain])
		}
	}
	return rw.ResponseWriter.Write(p)
}

type dashboardEndpoint struct {
	Method      string `json:"method"`
	Path        string `json:"path"`
	Service     string `json:"service"`
	Game        string `json:"game"`
	Description string `json:"description"`
}

func buildEndpointsList() []dashboardEndpoint {
	s := rl.Store
	s.Mu.RLock()
	out := make([]dashboardEndpoint, 0, len(s.Endpoints)+1)
	for _, ep := range s.Endpoints {
		if ep.Category == "Dashboard" {
			continue
		}
		out = append(out, dashboardEndpoint{
			Method:      ep.Method,
			Path:        ep.Path,
			Service:     ep.Category,
			Game:        "rocketleague",
			Description: ep.Description,
		})
	}
	s.Mu.RUnlock()

	for _, ep := range fortnite.EndpointsCatalog() {
		out = append(out, dashboardEndpoint{
			Method:      ep.Method,
			Path:        ep.Path,
			Service:     ep.Service,
			Game:        "fortnite",
			Description: ep.Description,
		})
	}
	for _, ep := range valorant.EndpointsCatalog() {
		out = append(out, dashboardEndpoint{
			Method:      ep.Method,
			Path:        ep.Path,
			Service:     ep.Service,
			Game:        "valorant",
			Description: ep.Description,
		})
	}
	for _, ep := range projectplaytime.EndpointsCatalog() {
		out = append(out, dashboardEndpoint{
			Method:      ep.Method,
			Path:        ep.Path,
			Service:     ep.Service,
			Game:        "projectplaytime",
			Description: ep.Description,
		})
	}
	return out
}

func buildHandler() http.Handler {
	s := rl.Store
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		path := r.URL.Path

		if strings.EqualFold(r.Header.Get("Upgrade"), "websocket") {
			fullURL := r.URL.RequestURI()
			if path == "/ws/fortnite/matchmaker" || strings.HasPrefix(r.Header.Get("Authorization"), "Epic-Signed") {
				logRequestLine("WSS", fullURL, http.StatusSwitchingProtocols, true)
				fn.HandleMatchmakerWS(w, r)
				return
			}
			if path == "/ws/fortnite/xmpp" || strings.Contains(strings.ToLower(r.Header.Get("Sec-WebSocket-Protocol")), "xmpp") {
				logRequestLine("WSS", fullURL, http.StatusSwitchingProtocols, true)
				fn.HandleXMPPWS(w, r)
				return
			}
			if strings.HasPrefix(path, "/ws") {
				logRequestLine("WSS", fullURL, http.StatusSwitchingProtocols, true)
				if strings.HasPrefix(path, "/ws/eos/") {
					rlresp.HandleEOSStompWebSocket(s, w, r)
					return
				}
				rl.HandleWebSocket(w, r)
				return
			}
		}

		switch path {
		case "/", "/dashboard":
			w.Header().Set("Content-Type", "text/html; charset=utf-8")
			w.WriteHeader(http.StatusOK)
			_, _ = w.Write(dashboardHTML)
			return
		case "/favicon.ico", "/__nihon/nihon.png":
			w.Header().Set("Content-Type", "image/png")
			w.WriteHeader(http.StatusOK)
			_, _ = w.Write(nihonLogoPNG)
			return
		case "/__nihon/fortnite.png":
			w.Header().Set("Content-Type", "image/png")
			w.WriteHeader(http.StatusOK)
			_, _ = w.Write(fortniteIconPNG)
			return
		case "/__nihon/rocketleague.png":
			w.Header().Set("Content-Type", "image/png")
			w.WriteHeader(http.StatusOK)
			_, _ = w.Write(rocketLeagueIconPNG)
			return
		case "/__nihon/playtime.ico":
			w.Header().Set("Content-Type", "image/x-icon")
			w.WriteHeader(http.StatusOK)
			_, _ = w.Write(playtimeIconICO)
			return
		case "/__nihon/nihon_image.png", "/SpecialEvent/Images/Nihon/nihon_image.png":
			w.Header().Set("Content-Type", "image/png")
			w.Header().Set("Cache-Control", "public, max-age=86400")
			w.WriteHeader(http.StatusOK)
			_, _ = w.Write(nihonNewsPNG)
			logRequestLine(r.Method, r.URL.RequestURI(), http.StatusOK, true)
			return
		case "/__nihon/endpoints":
			rlresp.WriteJSON(w, http.StatusOK, buildEndpointsList())
			return
		case "/__nihon/status", "/api/dashboard/state":
			rlresp.WriteJSON(w, http.StatusOK, s.Snapshot())
			return
		case "/__nihon/console":
			rlresp.WriteJSON(w, http.StatusOK, s.GetConsoleLines())
			return
		case "/__nihon/console/clear":
			if r.Method == http.MethodPost {
				s.ClearConsoleLines()
				rlresp.WriteJSON(w, http.StatusOK, map[string]any{"cleared": true})
				return
			}
		case "/api/dashboard/clear":
			if r.Method == http.MethodPost {
				s.ClearLogs()
				rlresp.WriteJSON(w, http.StatusOK, map[string]any{"cleared": true})
				return
			}
		case "/api/dashboard/shop/randomize":
			if r.Method == http.MethodPost {
				s.RandomizeShop()
				rlresp.WriteJSON(w, http.StatusOK, s.Snapshot())
				return
			}
		case "/api/valorant/profile":
			if r.Method == http.MethodPost {
				var req struct {
					GameName string `json:"gameName"`
					TagLine  string `json:"tagLine"`
					PUUID    string `json:"puuid"`
				}
				if err := json.NewDecoder(r.Body).Decode(&req); err == nil {
					val.State.SetProfile(req.GameName, req.TagLine, req.PUUID)
				}
			}
			a := val.State.Get(val.State.Active())
			resp := map[string]any{
				"gameName": a.GameName,
				"tagLine":  a.TagLine,
				"puuid":    a.PUUID,
			}
			rlresp.WriteJSON(w, http.StatusOK, resp)
			return
		case "/api/dashboard/profile":
			if r.Method == http.MethodPost {
				var req struct {
					DisplayName  string `json:"displayName"`
					AccountID    string `json:"accountId"`
					ExchangeCode string `json:"exchangeCode"`
					UnlockAll    *bool  `json:"unlockAll"`
					PassTier     *int   `json:"passTier"`
					Credits      *int   `json:"credits"`
				}
				assignedAccountID := ""
				if err := json.NewDecoder(r.Body).Decode(&req); err == nil {
					s.Mu.Lock()
					dn := strings.TrimSpace(req.DisplayName)
					aid := strings.TrimSpace(req.AccountID)
					code := strings.TrimSpace(req.ExchangeCode)
					if aid == "" {
						aid = s.Profile.AccountID
					}
					if dn != "" {
						if existing := s.FindAccountByIDLocked(aid); existing != nil && !strings.EqualFold(existing.DisplayName, dn) {
							if matches := s.FindAccountsByDisplayNameLocked(dn); len(matches) > 0 {
								aid = matches[0].AccountID
							} else {
								aid = rlprofile.DeterministicAccountID(dn)
							}
						}
						s.Profile.DisplayName = dn
					}
					if aid != "" {
						s.Profile.AccountID = aid
					}
					acc := s.UpsertAccountLocked(s.Profile.AccountID, s.Profile.DisplayName)
					s.Profile.ProductUserID = acc.ProductUserID
					s.Profile.OrganizationUserID = acc.OrganizationUserID
					assignedAccountID = acc.AccountID
					if code != "" {
						s.ExchangeCodes[code] = acc.AccountID
					}
					if req.UnlockAll != nil {
						s.Cosmetics.UnlockAll = *req.UnlockAll
						ppt.SetUnlockAll(*req.UnlockAll)
					}
					if req.PassTier != nil && *req.PassTier >= 1 {
						s.RocketPass.Tier = *req.PassTier
					}
					if req.Credits != nil && *req.Credits >= 0 {
						s.Cosmetics.Credits = *req.Credits
					}
					fnDisplayName := s.Profile.DisplayName
					s.Mu.Unlock()
					if fnDisplayName != "" {
						fn.Store.SetDefaultProfile(fnDisplayName, "")
					}
				}
				snap := s.Snapshot()
				if assignedAccountID != "" {
					snap["assignedAccountId"] = assignedAccountID
				}
				rlresp.WriteJSON(w, http.StatusOK, snap)
				return
			}
		}

		var reqBytes []byte
		if r.Body != nil {
			reqBytes, _ = io.ReadAll(io.LimitReader(r.Body, 4*1024*1024))
			r.Body = io.NopCloser(bytes.NewReader(reqBytes))
		}

		rec := &responseRecorder{ResponseWriter: w, status: http.StatusOK}
		start := time.Now()
		catalogKey, category := routeRequest(rec, r)
		dur := time.Since(start)

		s.RecordHit(catalogKey, category, r.Method, path, r.URL.RawQuery, rec.status, dur, reqBytes, rec.body.Bytes())

		logRequestLine(r.Method, r.URL.RequestURI(), rec.status, category != "Other")

		if path == "/rpc/Auth/AuthPlayer/v2" && rec.status == http.StatusOK {
			s.Mu.RLock()
			dn := s.Profile.DisplayName
			s.Mu.RUnlock()
			logClientConnected(dn, detectGameFromRequest(r))
		} else if (path == "/account/api/oauth/token" || (path == "/epic/oauth/v2/token" && category == "Fortnite Auth v2")) && rec.status == http.StatusOK {
			fn.Store.Mu.Lock()
			dn := fn.Store.DefaultAccountLocked().DisplayName
			fn.Store.Mu.Unlock()
			logClientConnected(dn, "Fortnite")
		} else if strings.HasPrefix(category, "ProjectPlaytime") && rec.status == http.StatusOK {
			if dn := ppt.State.ActiveUsername(); dn != "" {
				logClientConnected(dn, "ProjectPlaytime")
			}
		}
	})
}

func routeRequest(w http.ResponseWriter, r *http.Request) (catalogKey, category string) {
	if key, cat, ok := ppt.RouteHTTP(w, r); ok {
		return key, cat
	}
	if key, cat, ok := fn.RouteHTTP(w, r); ok {
		return key, cat
	}
	if key, cat, ok := val.RouteHTTP(w, r); ok {
		return key, cat
	}
	if key, cat, ok := rl.RouteHTTP(w, r); ok {
		return key, cat
	}
	rlresp.WriteJSON(w, http.StatusNotFound, map[string]any{
		"nihon": "unhandled",
		"path":  r.URL.Path,
	})
	return r.Method + " " + r.URL.Path, "Other"
}

func StartServer(port int) (int, error) {
	serverMu.Lock()
	defer serverMu.Unlock()

	if server != nil {
		_, p, err := net.SplitHostPort(server.Addr)
		if err != nil {
			return -1, err
		}
		var bound int
		if _, err := fmt.Sscanf(p, "%d", &bound); err != nil {
			return -1, err
		}
		return bound, nil
	}

	listener, err := net.Listen("tcp", fmt.Sprintf("127.0.0.1:%d", port))
	if err != nil {
		return -1, err
	}

	boundAddr := listener.Addr().String()
	rl.Store.SetBoundAddr(boundAddr)
	fn.SetBoundAddr(boundAddr)

	server = &http.Server{
		Addr:              boundAddr,
		Handler:           buildHandler(),
		ReadHeaderTimeout: 10 * time.Second,
	}
	go func(srv *http.Server, ln net.Listener) {
		_ = srv.Serve(ln)
	}(server, listener)

	return listener.Addr().(*net.TCPAddr).Port, nil
}

func StopServer() int {
	serverMu.Lock()
	defer serverMu.Unlock()

	if server == nil {
		return 1
	}
	ctx, cancel := context.WithTimeout(context.Background(), 3*time.Second)
	defer cancel()
	err := server.Shutdown(ctx)
	server = nil
	if err != nil {
		return -1
	}
	return 0
}

func main() {
	enableWindowsANSI()

	port := flag.Int("port", 5595, "port to bind on 127.0.0.1")
	valPort := flag.Int("val-port", 8888, "port to bind VALORANT Riot Client remoting HTTPS/WSS on 127.0.0.1")
	displayName := flag.String("name", "", "override default local player display name")
	valName := flag.String("val-name", "", "override default VALORANT Riot ID game name")
	valTag := flag.String("val-tag", "", "override default VALORANT Riot ID tag line")
	flag.Parse()

	if *valName != "" || *valTag != "" {
		val.State.SetProfile(*valName, *valTag, "")
	}

	if *displayName != "" {
		rl.Store.Mu.Lock()
		rl.Store.Profile.DisplayName = *displayName
		rl.Store.Mu.Unlock()
		fn.Store.SetDefaultProfile(*displayName, "")
		ppt.SetUsername(*displayName)
	}

	bound, err := StartServer(*port)
	if err != nil {
		fmt.Fprintf(os.Stderr, "%s[ERROR] failed to start nihon backend on 127.0.0.1:%d: %v%s\n", ansiRed, *port, err, ansiReset)
		os.Exit(1)
	}

	valBound, valErr := val.StartRemotingServer(*valPort, logRequestLine)

	fmt.Printf("%s[LIVE]%s Nihon is up on %d!\n", ansiGreen, ansiReset, bound)
	rl.Store.AddConsoleLine(
		rlprofile.ConsoleSegment{Text: "[LIVE]", Color: "green"},
		rlprofile.ConsoleSegment{Text: fmt.Sprintf(" Nihon is up on %d!", bound)},
	)
	fmt.Printf("%s[DASHBOARD]%s Nihon dashboard on %d.\n", ansiPink, ansiReset, bound)
	rl.Store.AddConsoleLine(
		rlprofile.ConsoleSegment{Text: "[DASHBOARD]", Color: "pink"},
		rlprofile.ConsoleSegment{Text: fmt.Sprintf(" Nihon dashboard on %d.", bound)},
	)
	if valErr == nil {
		fmt.Printf("%s[VALORANT]%s Riot Client remoting (HTTPS/WSS) on %d.\n", ansiViolet, ansiReset, valBound)
		rl.Store.AddConsoleLine(
			rlprofile.ConsoleSegment{Text: "[VALORANT]", Color: "violet"},
			rlprofile.ConsoleSegment{Text: fmt.Sprintf(" Riot Client remoting (HTTPS/WSS) on %d.", valBound)},
		)
	}
	fmt.Printf("%s[INFO]%s The backend supports Fortnite, Rocket League, Valorant, and Project Playtime at the same time.\n", ansiCyan, ansiReset)
	rl.Store.AddConsoleLine(
		rlprofile.ConsoleSegment{Text: "[INFO]", Color: "cyan"},
		rlprofile.ConsoleSegment{Text: " The backend supports Fortnite, Rocket League, Valorant, and Project Playtime at the same time."},
	)

	sig := make(chan os.Signal, 1)
	signal.Notify(sig, os.Interrupt, syscall.SIGTERM)
	<-sig

	fmt.Println("\nShutting down...")
	StopServer()
}
