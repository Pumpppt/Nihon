package responses

import (
	"encoding/json"
	"fmt"
	"strconv"
	"strings"
	"sync"
	"time"

	"nihon/backend/RocketLeague/profile"
)

type psyNetClient struct {
	accountID string
	sessionID string
	chMu      sync.Mutex
	chSeq     map[string]int64
	send      func(frame []byte) error
}

type psyNetHub struct {
	mu      sync.RWMutex
	clients map[string][]*psyNetClient
}

var defaultPsyNetHub = &psyNetHub{
	clients: make(map[string][]*psyNetClient),
}

func normalizeAccountID(raw string) string {
	raw = strings.TrimSpace(raw)
	if raw == "" {
		return ""
	}
	if strings.Contains(raw, "|") {
		parts := strings.Split(raw, "|")
		if len(parts) >= 2 && strings.TrimSpace(parts[1]) != "" {
			return strings.TrimSpace(parts[1])
		}
	}
	return raw
}

func formatEpicPlayerID(accountID string) string {
	accountID = normalizeAccountID(accountID)
	if accountID == "" {
		return "Unknown|0|0"
	}
	return fmt.Sprintf("Epic|%s|0", accountID)
}

func (h *psyNetHub) register(c *psyNetClient) {
	id := normalizeAccountID(c.accountID)
	if id == "" {
		return
	}
	c.accountID = id
	if c.chSeq == nil {
		c.chSeq = make(map[string]int64)
	}
	h.mu.Lock()
	defer h.mu.Unlock()
	h.clients[id] = append(h.clients[id], c)
}

func (h *psyNetHub) unregister(c *psyNetClient) {
	id := normalizeAccountID(c.accountID)
	if id == "" {
		return
	}
	h.mu.Lock()
	defer h.mu.Unlock()
	list := h.clients[id]
	for i, existing := range list {
		if existing == c {
			h.clients[id] = append(list[:i], list[i+1:]...)
			break
		}
	}
	if len(h.clients[id]) == 0 {
		delete(h.clients, id)
	}
}

func (h *psyNetHub) push(accountID, service, channel string, payload any) {
	id := normalizeAccountID(accountID)
	if id == "" {
		return
	}
	body, err := json.Marshal(payload)
	if err != nil {
		return
	}
	psyTime := strconv.FormatInt(time.Now().UTC().Unix(), 10)
	sig := SignPsyNetResponse(psyTime, body)

	h.mu.RLock()
	targets := append([]*psyNetClient(nil), h.clients[id]...)
	h.mu.RUnlock()

	for _, c := range targets {
		var sb strings.Builder
		sb.WriteString("PsyService: ")
		sb.WriteString(service)
		sb.WriteString("\r\n")
		if channel != "" {
			c.chMu.Lock()
			if c.chSeq == nil {
				c.chSeq = make(map[string]int64)
			}
			c.chSeq[channel]++
			seq := c.chSeq[channel]
			c.chMu.Unlock()

			sb.WriteString("PsyChannelName: ")
			sb.WriteString(channel)
			sb.WriteString("\r\n")
			sb.WriteString(fmt.Sprintf("PsyChannelID: %d\r\n", seq))
			if seq == 1 {
				sb.WriteString("PsyChannelFirst: true\r\n")
			}
		}
		sb.WriteString("PsyTime: ")
		sb.WriteString(psyTime)
		sb.WriteString("\r\n")
		sb.WriteString("PsySig: ")
		sb.WriteString(sig)
		sb.WriteString("\r\n\r\n")
		sb.Write(body)
		_ = c.send([]byte(sb.String()))
	}
}

type PartyInfo struct {
	PartyID         string `json:"PartyID"`
	CreatedAt       int64  `json:"CreatedAt"`
	CreatedByUserID string `json:"CreatedByUserID"`
	JoinID          string `json:"JoinID"`
}

type PartyMember struct {
	PartyID   string `json:"PartyID"`
	UserID    string `json:"UserID"`
	UserName  string `json:"UserName"`
	JoinedAt  int64  `json:"JoinedAt"`
	Role      string `json:"Role"`
	AccountID string `json:"-"`
}

type PartyInvite struct {
	PartyID      string `json:"PartyID"`
	JoinID       string `json:"JoinID"`
	FromUserId   string `json:"FromUserId"`
	FromUserName string `json:"FromUserName"`
	ForUserId    string `json:"ForUserId"`
	CreatedAt    int64  `json:"CreatedAt"`
}

type Party struct {
	Info       PartyInfo
	Members    []*PartyMember
	CachedMsgs map[string][]string
}

type partyManager struct {
	mu            sync.RWMutex
	parties       map[string]*Party
	playerToParty map[string]string
	invites       map[string][]*PartyInvite
}

var defaultPartyManager = &partyManager{
	parties:       make(map[string]*Party),
	playerToParty: make(map[string]string),
	invites:       make(map[string][]*PartyInvite),
}

func (pm *partyManager) removePlayerLocked(accountID string) (*Party, bool) {
	accountID = normalizeAccountID(accountID)
	partyID, ok := pm.playerToParty[accountID]
	if !ok {
		return nil, false
	}
	delete(pm.playerToParty, accountID)
	p, ok := pm.parties[partyID]
	if !ok {
		return nil, false
	}
	ownerChanged := false
	wasOwner := false
	for i, m := range p.Members {
		if m.AccountID == accountID {
			if strings.EqualFold(m.Role, "Owner") {
				wasOwner = true
			}
			p.Members = append(p.Members[:i], p.Members[i+1:]...)
			break
		}
	}
	if p.CachedMsgs != nil {
		delete(p.CachedMsgs, accountID)
	}
	if len(p.Members) == 0 {
		delete(pm.parties, partyID)
		return p, false
	}
	if wasOwner {
		p.Members[0].Role = "Owner"
		ownerChanged = true
	}
	return p, ownerChanged
}

func (pm *partyManager) HandleDisconnect(accountID string) {
	accountID = normalizeAccountID(accountID)
	if accountID == "" {
		return
	}
	pm.mu.Lock()
	p, ownerChanged := pm.removePlayerLocked(accountID)
	var remaining []string
	var infoCopy PartyInfo
	var membersCopy []*PartyMember
	var newOwner string
	if p != nil && len(p.Members) > 0 {
		infoCopy = p.Info
		membersCopy = append([]*PartyMember(nil), p.Members...)
		newOwner = p.Members[0].UserID
		for _, m := range p.Members {
			remaining = append(remaining, m.AccountID)
		}
	}
	pm.mu.Unlock()

	if len(remaining) > 0 {
		leftID := formatEpicPlayerID(accountID)
		ch := "party:" + infoCopy.PartyID
		for _, mid := range remaining {
			defaultPsyNetHub.push(mid, "Party/UserLeft", ch, map[string]any{
				"PartyID":          infoCopy.PartyID,
				"NotificationType": "UserLeft",
				"FromUserId":       leftID,
				"FromEpicUserID":   leftID,
				"ForUserId":        formatEpicPlayerID(mid),
				"PlayerID":         leftID,
				"UserID":           leftID,
				"CreatedAt":        time.Now().UTC().Unix(),
			})
			if ownerChanged {
				defaultPsyNetHub.push(mid, "Party/PartyOwnerChanged", ch, map[string]any{
					"PartyID":          infoCopy.PartyID,
					"NotificationType": "PartyOwnerChanged",
					"FromUserId":       newOwner,
					"FromEpicUserID":   newOwner,
					"NewOwnerID":       newOwner,
					"ForUserId":        formatEpicPlayerID(mid),
					"Info":             infoCopy,
					"Members":          membersCopy,
					"CreatedAt":        time.Now().UTC().Unix(),
				})
			}
		}
	}
}

func lookupDisplayName(s *profile.Store, accountID, fallback string) string {
	accountID = normalizeAccountID(accountID)
	if accountID != "" {
		s.Mu.RLock()
		if rec := s.FindAccountByIDLocked(accountID); rec != nil && rec.DisplayName != "" {
			dn := rec.DisplayName
			s.Mu.RUnlock()
			return dn
		}
		s.Mu.RUnlock()
	}
	if fallback != "" {
		return fallback
	}
	return "Player"
}

func pickStr(m map[string]any, keys ...string) string {
	for _, k := range keys {
		if v, ok := m[k]; ok {
			if s, ok := v.(string); ok && strings.TrimSpace(s) != "" {
				return strings.TrimSpace(s)
			}
		}
	}
	return ""
}

func HandlePartyRPC(s *profile.Store, senderAccountID, service string, reqBody []byte) map[string]any {
	lower := strings.ToLower(service)
	var raw map[string]any
	_ = json.Unmarshal(reqBody, &raw)
	if raw == nil {
		raw = map[string]any{}
	}

	reqPlayerID := pickStr(raw, "PlayerID", "PrimaryPlayerID", "LocalPlayerID", "UserID", "FromUserId", "InviterID", "SenderID")
	if senderAccountID == "" {
		senderAccountID = normalizeAccountID(reqPlayerID)
	}
	if senderAccountID == "" {
		s.Mu.RLock()
		senderAccountID = s.Profile.AccountID
		s.Mu.RUnlock()
	}
	senderPlayerID := formatEpicPlayerID(senderAccountID)
	senderName := lookupDisplayName(s, senderAccountID, pickStr(raw, "PlayerName", "UserName", "FromUserName", "SenderName"))

	switch {
	case strings.HasPrefix(lower, "party/getplayerpartyinfo"):
		defaultPartyManager.mu.RLock()
		invs := append([]*PartyInvite(nil), defaultPartyManager.invites[senderAccountID]...)
		if invs == nil {
			invs = []*PartyInvite{}
		}
		res := map[string]any{
			"Invites": invs,
		}
		if pid, ok := defaultPartyManager.playerToParty[senderAccountID]; ok {
			if p, ok := defaultPartyManager.parties[pid]; ok {
				res["Info"] = p.Info
				res["Members"] = append([]*PartyMember(nil), p.Members...)
			}
		}
		defaultPartyManager.mu.RUnlock()
		return map[string]any{"Result": res}

	case strings.HasPrefix(lower, "party/createparty"):
		now := time.Now().UTC().Unix()
		defaultPartyManager.mu.Lock()
		defaultPartyManager.removePlayerLocked(senderAccountID)
		partyID := profile.RandomHex(4)
		joinID := profile.RandomHex(8)
		member := &PartyMember{
			PartyID:   partyID,
			UserID:    senderPlayerID,
			UserName:  senderName,
			JoinedAt:  now,
			Role:      "Owner",
			AccountID: senderAccountID,
		}
		p := &Party{
			Info: PartyInfo{
				PartyID:         partyID,
				CreatedAt:       now,
				CreatedByUserID: senderPlayerID,
				JoinID:          joinID,
			},
			Members:    []*PartyMember{member},
			CachedMsgs: make(map[string][]string),
		}
		defaultPartyManager.parties[partyID] = p
		defaultPartyManager.playerToParty[senderAccountID] = partyID
		defaultPartyManager.mu.Unlock()

		return map[string]any{
			"Result": map[string]any{
				"Info":    p.Info,
				"Members": []*PartyMember{member},
			},
		}

	case strings.HasPrefix(lower, "party/sendpartyinvite"):
		partyID := pickStr(raw, "PartyID")
		inviteeRaw := pickStr(raw, "InviteeID", "ForUserId", "TargetPlayerID", "ToPlayerID", "PlayerID", "RecipientID")
		inviteeAccID := normalizeAccountID(inviteeRaw)

		defaultPartyManager.mu.Lock()
		if partyID == "" {
			partyID = defaultPartyManager.playerToParty[senderAccountID]
		}
		var infoCopy PartyInfo
		var membersCopy []*PartyMember
		if p, ok := defaultPartyManager.parties[partyID]; ok {
			infoCopy = p.Info
			membersCopy = append([]*PartyMember(nil), p.Members...)
		}
		var inv *PartyInvite
		if inviteeAccID != "" && partyID != "" {
			inv = &PartyInvite{
				PartyID:      partyID,
				JoinID:       infoCopy.JoinID,
				FromUserId:   senderPlayerID,
				FromUserName: senderName,
				ForUserId:    formatEpicPlayerID(inviteeAccID),
				CreatedAt:    time.Now().UTC().Unix(),
			}
			existing := defaultPartyManager.invites[inviteeAccID]
			filtered := make([]*PartyInvite, 0, len(existing)+1)
			for _, e := range existing {
				if e.PartyID != partyID {
					filtered = append(filtered, e)
				}
			}
			defaultPartyManager.invites[inviteeAccID] = append(filtered, inv)
		}
		defaultPartyManager.mu.Unlock()

		if inv != nil {
			defaultPsyNetHub.push(inviteeAccID, "Party/UserInvited", "", map[string]any{
				"PartyID":          inv.PartyID,
				"JoinID":           inv.JoinID,
				"NotificationType": "UserInvited",
				"FromUserId":       inv.FromUserId,
				"FromUserName":     inv.FromUserName,
				"FromEpicUserID":   senderPlayerID,
				"ForUserId":        inv.ForUserId,
				"CreatedAt":        inv.CreatedAt,
				"Info":             infoCopy,
				"Members":          membersCopy,
			})
		}

		return map[string]any{"Result": map[string]any{}}

	case strings.HasPrefix(lower, "party/sendpartyjoinrequest"):
		targetRaw := pickStr(raw, "PlayerID", "TargetPlayerID", "ForUserId")
		targetAccID := normalizeAccountID(targetRaw)

		defaultPartyManager.mu.RLock()
		partyID := defaultPartyManager.playerToParty[targetAccID]
		ownerAccID := targetAccID
		if p, ok := defaultPartyManager.parties[partyID]; ok && len(p.Members) > 0 {
			for _, m := range p.Members {
				if strings.EqualFold(m.Role, "Owner") {
					ownerAccID = m.AccountID
					break
				}
			}
		}
		defaultPartyManager.mu.RUnlock()

		if ownerAccID != "" && partyID != "" {
			defaultPsyNetHub.push(ownerAccID, "Party/JoinRequestReceived", "", map[string]any{
				"PartyID":      partyID,
				"FromUserId":   senderPlayerID,
				"FromUserName": senderName,
				"ForUserId":    formatEpicPlayerID(ownerAccID),
				"CreatedAt":    time.Now().UTC().Unix(),
			})
		}
		return map[string]any{"Result": map[string]any{}}

	case strings.HasPrefix(lower, "party/acceptpartyjoinrequest"):
		requesterRaw := pickStr(raw, "PlayerID", "FromUserId", "RequesterID", "TargetPlayerID")
		requesterAccID := normalizeAccountID(requesterRaw)

		defaultPartyManager.mu.RLock()
		partyID := pickStr(raw, "PartyID")
		if partyID == "" {
			partyID = defaultPartyManager.playerToParty[senderAccountID]
		}
		var infoCopy PartyInfo
		if p, ok := defaultPartyManager.parties[partyID]; ok {
			infoCopy = p.Info
		}
		defaultPartyManager.mu.RUnlock()

		if requesterAccID != "" && partyID != "" {
			defaultPsyNetHub.push(requesterAccID, "Party/JoinRequestAccepted", "", map[string]any{
				"PartyID":      partyID,
				"JoinID":       infoCopy.JoinID,
				"FromUserId":   senderPlayerID,
				"FromUserName": senderName,
				"ForUserId":    formatEpicPlayerID(requesterAccID),
				"CreatedAt":    time.Now().UTC().Unix(),
			})
		}
		return map[string]any{"Result": map[string]any{}}

	case strings.HasPrefix(lower, "party/joinparty"):
		partyID := pickStr(raw, "PartyID")
		joinID := pickStr(raw, "JoinID")
		now := time.Now().UTC().Unix()

		defaultPartyManager.mu.Lock()
		p, ok := defaultPartyManager.parties[partyID]
		if !ok && joinID != "" {
			for _, candidate := range defaultPartyManager.parties {
				if candidate.Info.JoinID == joinID {
					p = candidate
					partyID = candidate.Info.PartyID
					ok = true
					break
				}
			}
		}
		if !ok {
			for _, candidate := range defaultPartyManager.parties {
				p = candidate
				partyID = candidate.Info.PartyID
				ok = true
				break
			}
		}
		if !ok {
			defaultPartyManager.mu.Unlock()
			return map[string]any{"Result": map[string]any{}}
		}

		if oldPID, hasOld := defaultPartyManager.playerToParty[senderAccountID]; hasOld && oldPID != partyID {
			defaultPartyManager.removePlayerLocked(senderAccountID)
		}

		if existing := defaultPartyManager.invites[senderAccountID]; len(existing) > 0 {
			filtered := make([]*PartyInvite, 0, len(existing))
			for _, e := range existing {
				if e.PartyID != partyID {
					filtered = append(filtered, e)
				}
			}
			defaultPartyManager.invites[senderAccountID] = filtered
		}

		var joinedMember *PartyMember
		for _, m := range p.Members {
			if m.AccountID == senderAccountID {
				joinedMember = m
				break
			}
		}
		if joinedMember == nil {
			joinedMember = &PartyMember{
				PartyID:   partyID,
				UserID:    senderPlayerID,
				UserName:  senderName,
				JoinedAt:  now,
				Role:      "Member",
				AccountID: senderAccountID,
			}
			p.Members = append(p.Members, joinedMember)
		}
		defaultPartyManager.playerToParty[senderAccountID] = partyID

		infoCopy := p.Info
		membersCopy := append([]*PartyMember(nil), p.Members...)
		cachedCopy := make(map[string][]string, len(p.CachedMsgs))
		for k, v := range p.CachedMsgs {
			if k != senderAccountID {
				cachedCopy[k] = append([]string(nil), v...)
			}
		}
		defaultPartyManager.mu.Unlock()

		ch := "party:" + partyID
		for _, m := range membersCopy {
			if m.AccountID == senderAccountID {
				continue
			}
			defaultPsyNetHub.push(m.AccountID, "Party/UserJoined", ch, map[string]any{
				"PartyID":          partyID,
				"NotificationType": "UserJoined",
				"FromUserId":       joinedMember.UserID,
				"FromUserName":     joinedMember.UserName,
				"FromEpicUserID":   joinedMember.UserID,
				"ForUserId":        m.UserID,
				"UserID":           joinedMember.UserID,
				"UserName":         joinedMember.UserName,
				"Role":             joinedMember.Role,
				"JoinedAt":         joinedMember.JoinedAt,
				"Member":           joinedMember,
				"Info":             infoCopy,
				"Members":          membersCopy,
				"CreatedAt":        now,
			})
		}

		if len(cachedCopy) > 0 {
			go func() {
				time.Sleep(350 * time.Millisecond)
				for ownerAcc, msgs := range cachedCopy {
					ownerUID := formatEpicPlayerID(ownerAcc)
					ownerName := lookupDisplayName(s, ownerAcc, "")
					for _, msg := range msgs {
						defaultPsyNetHub.push(senderAccountID, "Party/System", ch, map[string]any{
							"PartyID":          partyID,
							"NotificationType": "System",
							"FromUserId":       ownerUID,
							"FromUserName":     ownerName,
							"FromEpicUserID":   ownerUID,
							"ForUserId":        senderPlayerID,
							"UserID":           ownerUID,
							"SenderID":         ownerUID,
							"Content":          msg,
							"Message":          msg,
							"CreatedAt":        time.Now().UTC().Unix(),
						})
					}
				}
			}()
		}

		return map[string]any{
			"Result": map[string]any{
				"Info":    infoCopy,
				"Members": membersCopy,
			},
		}

	case strings.HasPrefix(lower, "party/leaveparty"):
		defaultPartyManager.HandleDisconnect(senderAccountID)
		return map[string]any{"Result": map[string]any{}}

	case strings.HasPrefix(lower, "party/kickpartymembers"), strings.HasPrefix(lower, "party/kickmember"):
		var kickedIDs []string
		for _, key := range []string{"Members", "PlayerIDs"} {
			if rawList, ok := raw[key].([]any); ok {
				for _, v := range rawList {
					if str, ok := v.(string); ok {
						kickedIDs = append(kickedIDs, normalizeAccountID(str))
					}
				}
			}
		}
		if single := pickStr(raw, "KickedPlayerID", "TargetPlayerID", "PlayerID"); single != "" && single != senderPlayerID {
			kickedIDs = append(kickedIDs, normalizeAccountID(single))
		}
		for _, kid := range kickedIDs {
			if kid != "" && kid != senderAccountID {
				defaultPartyManager.mu.RLock()
				pid := defaultPartyManager.playerToParty[kid]
				defaultPartyManager.mu.RUnlock()
				defaultPartyManager.HandleDisconnect(kid)
				if pid != "" {
					defaultPsyNetHub.push(kid, "Party/UserKicked", "party:"+pid, map[string]any{
						"PartyID":          pid,
						"NotificationType": "UserKicked",
						"FromUserId":       senderPlayerID,
						"FromEpicUserID":   senderPlayerID,
						"ForUserId":        formatEpicPlayerID(kid),
						"PlayerID":         formatEpicPlayerID(kid),
						"UserID":           formatEpicPlayerID(kid),
						"KickReason":       0,
						"CreatedAt":        time.Now().UTC().Unix(),
					})
				}
			}
		}
		return map[string]any{"Result": map[string]any{}}

	case strings.HasPrefix(lower, "party/changepartyowner"), strings.HasPrefix(lower, "party/changepartyleader"):
		newOwnerRaw := pickStr(raw, "NewOwnerID", "NewLeaderID", "LeaderID", "TargetPlayerID", "PlayerID")
		newOwnerAcc := normalizeAccountID(newOwnerRaw)
		defaultPartyManager.mu.Lock()
		partyID := pickStr(raw, "PartyID")
		if partyID == "" {
			partyID = defaultPartyManager.playerToParty[senderAccountID]
		}
		var infoCopy PartyInfo
		var membersCopy []*PartyMember
		var newOwnerID string
		if p, ok := defaultPartyManager.parties[partyID]; ok && newOwnerAcc != "" {
			newOwnerID = formatEpicPlayerID(newOwnerAcc)
			for _, m := range p.Members {
				if m.AccountID == newOwnerAcc {
					m.Role = "Owner"
				} else {
					m.Role = "Member"
				}
			}
			infoCopy = p.Info
			membersCopy = append([]*PartyMember(nil), p.Members...)
		}
		defaultPartyManager.mu.Unlock()

		if newOwnerID != "" {
			ch := "party:" + partyID
			for _, m := range membersCopy {
				defaultPsyNetHub.push(m.AccountID, "Party/PartyOwnerChanged", ch, map[string]any{
					"PartyID":          partyID,
					"NotificationType": "PartyOwnerChanged",
					"FromUserId":       newOwnerID,
					"FromEpicUserID":   newOwnerID,
					"NewOwnerID":       newOwnerID,
					"ForUserId":        m.UserID,
					"Info":             infoCopy,
					"Members":          membersCopy,
					"CreatedAt":        time.Now().UTC().Unix(),
				})
			}
		}
		return map[string]any{"Result": map[string]any{}}

	case strings.HasPrefix(lower, "party/sendpartymessage"), strings.HasPrefix(lower, "party/sendpartychatmessage"), strings.HasPrefix(lower, "party/sendsignedpartychatmessage"):
		partyID := pickStr(raw, "PartyID")
		msgStr := pickStr(raw, "Message", "Content", "Data", "MessageData")
		defaultPartyManager.mu.Lock()
		if partyID == "" {
			partyID = defaultPartyManager.playerToParty[senderAccountID]
		}
		var membersCopy []*PartyMember
		if p, ok := defaultPartyManager.parties[partyID]; ok {
			membersCopy = append([]*PartyMember(nil), p.Members...)
			if !strings.Contains(lower, "chat") && msgStr != "" {
				if p.CachedMsgs == nil {
					p.CachedMsgs = make(map[string][]string)
				}
				list := p.CachedMsgs[senderAccountID]
				if len(list) >= 12 {
					list = list[len(list)-11:]
				}
				p.CachedMsgs[senderAccountID] = append(list, msgStr)
			}
		}
		defaultPartyManager.mu.Unlock()

		if len(membersCopy) > 0 {
			pushSvc := "Party/System"
			notifType := "System"
			if strings.Contains(lower, "signed") {
				pushSvc = "Party/SignedChatMessage"
				notifType = "SignedChatMessage"
			} else if strings.Contains(lower, "chat") {
				pushSvc = "Party/ChatMessage"
				notifType = "ChatMessage"
			}
			ch := "party:" + partyID
			nowTs := time.Now().UTC().Unix()
			for _, m := range membersCopy {
				if m.AccountID == senderAccountID {
					continue
				}
				payload := map[string]any{
					"PartyID":          partyID,
					"NotificationType": notifType,
					"FromUserId":       senderPlayerID,
					"FromUserName":     senderName,
					"FromEpicUserID":   senderPlayerID,
					"ForUserId":        m.UserID,
					"UserID":           senderPlayerID,
					"SenderID":         senderPlayerID,
					"Message":          msgStr,
					"Content":          msgStr,
					"CreatedAt":        nowTs,
				}
				if md, ok := raw["MessageData"]; ok && md != nil {
					payload["MessageData"] = md
				}
				defaultPsyNetHub.push(m.AccountID, pushSvc, ch, payload)
			}
		}
		return map[string]any{"Result": map[string]any{}}

	default:
		return map[string]any{"Result": map[string]any{}}
	}
}
