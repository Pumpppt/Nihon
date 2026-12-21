package profile

import (
	"fmt"
	"time"
)

type ChallengeCurrency struct {
	Id         int `json:"Id"`
	CurrencyID int `json:"CurrencyID"`
	Amount     int `json:"Amount"`
}

type ChallengeReward struct {
	Id             int                 `json:"Id"`
	XP             int                 `json:"XP"`
	Currency       []ChallengeCurrency `json:"Currency"`
	Products       []ProductItem       `json:"Products"`
	ProductHashIDs string              `json:"ProductHashIDs"`
}

type ChallengeRequirement struct {
	Id             int    `json:"Id"`
	DisplayName    string `json:"DisplayName"`
	RequiredCount  int    `json:"RequiredCount"`
	ProgressCount  int    `json:"ProgressCount"`
	ProgressChange int    `json:"ProgressChange"`
}

type ChallengeDefault struct {
	Id                         int                    `json:"Id"`
	Title                      string                 `json:"Title"`
	Description                string                 `json:"Description"`
	GroupId                    int                    `json:"GroupId"`
	Points                     int                    `json:"Points"`
	IsAchievement              bool                   `json:"bIsAchievement"`
	IsRepeatable               bool                   `json:"bIsRepeatable"`
	IsPremium                  bool                   `json:"bIsPremium"`
	AutoClaimRewards           bool                   `json:"bAutoClaimRewards"`
	XPUnlockLevel              int                    `json:"XPUnlockLevel"`
	RepeatLimit                int                    `json:"RepeatLimit"`
	IconUrl                    string                 `json:"IconUrl"`
	BackgroundURL              string                 `json:"BackgroundURL"`
	BackgroundColor            int                    `json:"BackgroundColor"`
	Rewards                    *ChallengeReward       `json:"Rewards"`
	Requirements               []ChallengeRequirement `json:"Requirements"`
	NotifyAvailableTitle       string                 `json:"NotifyAvailableTitle"`
	NotifyAvailableDescription string                 `json:"NotifyAvailableDescription"`
	NotifyAvailableImageURL    string                 `json:"NotifyAvailableImageURL"`
	NotifyCompleteTitle        string                 `json:"NotifyCompleteTitle"`
	NotifyCompleteDescription  string                 `json:"NotifyCompleteDescription"`
	NotifyCompleteImageURL     string                 `json:"NotifyCompleteImageURL"`
	UnlockChallengeIDs         []int                  `json:"UnlockChallengeIDs"`
	Sort                       int                    `json:"Sort"`
}

type ChallengeFolder struct {
	CodeName                 string            `json:"CodeName"`
	DisplayName              string            `json:"DisplayName"`
	ChallengeID              int               `json:"ChallengeID"`
	DefaultActiveIndex       int               `json:"DefaultActiveIndex"`
	StartTime                int64             `json:"StartTime"`
	EndTime                  int64             `json:"EndTime"`
	ChallengeType            int               `json:"ChallengeType"`
	ChallengeFolderSort      int               `json:"ChallengeFolderSort"`
	ChallengeIDs             []int             `json:"ChallengeIDs"`
	SubFolders               []ChallengeFolder `json:"SubFolders"`
	SubFolderNames           string            `json:"SubFolderNames"`
	LinkedFolderCodeName     string            `json:"LinkedFolderCodeName"`
	ActiveSubFolderStartTime int64             `json:"ActiveSubFolderStartTime"`
	ActiveSubFolderEndTime   int64             `json:"ActiveSubFolderEndTime"`
	Description              string            `json:"Description"`
	WidgetURL                string            `json:"WidgetURL"`
	DashboardURL             string            `json:"DashboardURL"`
}

type ChallengeRequirementProgress struct {
	ProgressCount  int `json:"ProgressCount"`
	ProgressChange int `json:"ProgressChange"`
}

type ChallengeProgress struct {
	Id                   int                            `json:"Id"`
	IsHidden             bool                           `json:"bIsHidden"`
	CompleteCount        int                            `json:"CompleteCount"`
	NotifyCompleted      bool                           `json:"bNotifyCompleted"`
	NotifyAvailable      bool                           `json:"bNotifyAvailable"`
	NotifyNewInfo        bool                           `json:"bNotifyNewInfo"`
	RewardsAvailable     bool                           `json:"bRewardsAvailable"`
	Complete             bool                           `json:"bComplete"`
	ProgressResetTimeUTC int64                          `json:"ProgressResetTimeUTC"`
	RequirementProgress  []ChallengeRequirementProgress `json:"RequirementProgress"`
}

type ChallengesState struct {
	Challenges []ChallengeDefault                  `json:"Challenges"`
	Folders    []ChallengeFolder                   `json:"Folders"`
	Progress   map[string]map[int]*ChallengeProgress `json:"-"`
}

func makeChallengeProduct(pid int, now int64) ProductItem {
	return ProductItem{
		ProductID:        pid,
		InstanceID:       fmt.Sprintf("%016x", uint64(0x50000000+pid)),
		Attributes:       []map[string]any{},
		SeriesID:         0,
		AddedTimestamp:   now,
		UpdatedTimestamp: now,
		TradeHold:        -2,
	}
}

func makeChallenge(
	id int,
	groupID int,
	sort int,
	title string,
	desc string,
	reqLabel string,
	reqCount int,
	xp int,
	credits int,
	productID int,
	premium bool,
	repeatable bool,
	repeatLimit int,
	iconURL string,
	bgURL string,
	now int64,
) ChallengeDefault {
	currencies := []ChallengeCurrency{}
	if credits > 0 {
		currencies = append(currencies, ChallengeCurrency{
			Id:         id*10 + 1,
			CurrencyID: 13,
			Amount:     credits,
		})
	}
	products := []ProductItem{}
	if productID > 0 {
		products = append(products, makeChallengeProduct(productID, now))
	}
	return ChallengeDefault{
		Id:               id,
		Title:            title,
		Description:      desc,
		GroupId:          groupID,
		Points:           10,
		IsAchievement:    false,
		IsRepeatable:     repeatable,
		IsPremium:        premium,
		AutoClaimRewards: false,
		XPUnlockLevel:    0,
		RepeatLimit:      repeatLimit,
		IconUrl:          iconURL,
		BackgroundURL:    bgURL,
		BackgroundColor:  0,
		Rewards: &ChallengeReward{
			Id:             id * 10,
			XP:             xp,
			Currency:       currencies,
			Products:       products,
			ProductHashIDs: "",
		},
		Requirements: []ChallengeRequirement{
			{
				Id:             id*10 + 1,
				DisplayName:    reqLabel,
				RequiredCount:  reqCount,
				ProgressCount:  0,
				ProgressChange: 0,
			},
		},
		NotifyAvailableTitle:       title,
		NotifyAvailableDescription: desc,
		NotifyAvailableImageURL:    iconURL,
		NotifyCompleteTitle:        title,
		NotifyCompleteDescription:  desc,
		NotifyCompleteImageURL:     iconURL,
		UnlockChallengeIDs:         []int{},
		Sort:                       sort,
	}
}

func DefaultChallenges() ChallengesState {
	now := time.Now().UTC().Unix()
	weekStart := now - 2*86400
	weekEnd := now + 5*86400
	seasonStart := now - 14*86400
	seasonEnd := now + 75*86400
	eventStart := now - 3*86400
	eventEnd := now + 21*86400

	iconPlay := "https://rl-cdn.psyonix.com/ChallengeIcons/Challenge_Play.jpg"
	iconDrop := "https://rl-cdn.psyonix.com/ChallengeIcons/Challenges_DropReward_Comp_9284754.png"
	bgSeason := "https://rl-cdn.psyonix.com/ChallengeBanners/Season25_ChallengeDashboard_A_bRPXv0FT0LBXcT1YCiSg.png"
	bgReward := "https://rl-cdn.psyonix.com/ChallengeBanners/Season_imagery_Reward.png"
	widgetWeekly := "https://rl-cdn.psyonix.com/SpecialEvent/Images/RL_U58_WeeklyChallenges_EventWidget_ojffe.png"
	widgetFrosty := "https://rl-cdn.psyonix.com/SpecialEvent/Images/FrostyFest/2026/FrostyFest_LTE_EventWidget_kvWTMJhFP9TZgpLGI3wNog.png"
	dashFrosty := "https://rl-cdn.psyonix.com/SpecialEvent/Images/FrostyFest/2026/FrostyFest_LTE_EventDashboard_p2NZBNjlqXjZhLg6D1uzNg.png"
	bgNux := "https://rl-cdn.psyonix.com/ChallengeBanners/NUX_Popup_Octane.png"

	challenges := []ChallengeDefault{
		makeChallenge(1001, 1, 1, "Online Warmup", "Play 3 Online Matches", "Play Online Matches", 3, 15000, 0, 0, false, false, 0, iconPlay, bgSeason, now),
		makeChallenge(1002, 1, 2, "Striker", "Score 5 Goals in Online Matches", "Score Goals", 5, 15000, 0, 0, false, false, 0, iconPlay, bgSeason, now),
		makeChallenge(1003, 1, 3, "Playmaker", "Get 3 Assists in Online Matches", "Get Assists", 3, 15000, 100, 0, false, false, 0, iconDrop, bgReward, now),
		makeChallenge(1004, 1, 4, "Goalkeeper", "Make 5 Saves or Epic Saves in Online Matches", "Make Saves", 5, 20000, 0, 0, true, false, 0, iconPlay, bgSeason, now),
		makeChallenge(1005, 1, 5, "Victory Lap", "Win 3 Online Matches", "Win Online Matches", 3, 20000, 150, 0, true, false, 0, iconDrop, bgReward, now),
		makeChallenge(1006, 1, 6, "Sharpshooter", "Get 10 Shots on Goal in Online Matches", "Shots on Goal", 10, 20000, 0, 11001, true, false, 0, iconDrop, bgReward, now),

		makeChallenge(2001, 2, 1, "Season Kickoff", "Play 10 Online Matches this Season", "Play Online Matches", 10, 25000, 0, 0, false, false, 0, iconPlay, bgSeason, now),
		makeChallenge(2002, 2, 2, "Goal Machine", "Score 25 Goals in Online Matches", "Score Goals", 25, 25000, 0, 11003, false, false, 0, iconDrop, bgReward, now),
		makeChallenge(2003, 2, 3, "Team Player", "Get 15 Assists in Online Matches", "Get Assists", 15, 25000, 200, 0, false, false, 0, iconPlay, bgSeason, now),
		makeChallenge(2004, 2, 4, "Brick Wall", "Make 20 Saves in Online Matches", "Make Saves", 20, 30000, 0, 11059, true, false, 0, iconDrop, bgReward, now),
		makeChallenge(2005, 2, 5, "MVP Mentality", "Earn 5 MVPs in Online Matches", "Earn MVPs", 5, 30000, 250, 0, true, false, 0, iconPlay, bgSeason, now),
		makeChallenge(2006, 2, 6, "Season Champion", "Win 15 Online Matches this Season", "Win Online Matches", 15, 35000, 0, 11062, true, false, 0, iconDrop, bgReward, now),

		makeChallenge(3001, 3, 1, "Frosty Warmup", "Play 5 Online Matches during Frosty Fest", "Play Online Matches", 5, 20000, 0, 11004, false, false, 0, iconPlay, dashFrosty, now),
		makeChallenge(3002, 3, 2, "Ice Breaker", "Score 10 Goals during Frosty Fest", "Score Goals", 10, 20000, 150, 0, false, false, 0, iconDrop, dashFrosty, now),
		makeChallenge(3003, 3, 3, "Cold Defense", "Make 8 Saves during Frosty Fest", "Make Saves", 8, 25000, 0, 11005, false, false, 0, iconDrop, dashFrosty, now),
		makeChallenge(3004, 3, 4, "Golden Gift", "Win 10 Online Matches (Repeatable)", "Win Online Matches", 10, 20000, 200, 0, false, true, 5, iconDrop, dashFrosty, now),

		makeChallenge(4001, 4, 1, "New Driver: Basics", "Complete Basic Training", "Complete Training", 1, 5000, 0, 0, false, false, 0, iconPlay, bgNux, now),
		makeChallenge(4002, 4, 2, "New Driver: First Match", "Play an Online Match", "Play Match", 1, 5000, 0, 0, false, false, 0, iconPlay, bgNux, now),
	}

	weeklyFolder := ChallengeFolder{
		CodeName:                 "Season25.Weekly",
		DisplayName:              "Weekly Challenges",
		ChallengeID:              0,
		DefaultActiveIndex:       0,
		StartTime:                weekStart,
		EndTime:                  weekEnd,
		ChallengeType:            1,
		ChallengeFolderSort:      0,
		ChallengeIDs:             []int{1001, 1002, 1003, 1004, 1005, 1006},
		SubFolders:               []ChallengeFolder{},
		SubFolderNames:           "",
		LinkedFolderCodeName:     "",
		ActiveSubFolderStartTime: weekStart,
		ActiveSubFolderEndTime:   weekEnd,
		Description:              "Complete weekly challenges to earn XP, Credits, and Item Drops.",
		WidgetURL:                widgetWeekly,
		DashboardURL:             bgSeason,
	}

	seasonStage1 := ChallengeFolder{
		CodeName:                 "Season25.Season.Stage1",
		DisplayName:              "Stage 1",
		ChallengeID:              0,
		DefaultActiveIndex:       0,
		StartTime:                seasonStart,
		EndTime:                  seasonEnd,
		ChallengeType:            2,
		ChallengeFolderSort:      0,
		ChallengeIDs:             []int{2001, 2002, 2003, 2004, 2005, 2006},
		SubFolders:               []ChallengeFolder{},
		SubFolderNames:           "",
		LinkedFolderCodeName:     "",
		ActiveSubFolderStartTime: seasonStart,
		ActiveSubFolderEndTime:   seasonEnd,
		Description:              "Stage 1 Season Challenges",
		WidgetURL:                bgSeason,
		DashboardURL:             bgSeason,
	}

	seasonFolder := ChallengeFolder{
		CodeName:                 "Season25.Season",
		DisplayName:              "Season 25 Challenges",
		ChallengeID:              0,
		DefaultActiveIndex:       0,
		StartTime:                seasonStart,
		EndTime:                  seasonEnd,
		ChallengeType:            2,
		ChallengeFolderSort:      1,
		ChallengeIDs:             []int{},
		SubFolders:               []ChallengeFolder{},
		SubFolderNames:           "Season25.Season.Stage1",
		LinkedFolderCodeName:     "",
		ActiveSubFolderStartTime: seasonStart,
		ActiveSubFolderEndTime:   seasonEnd,
		Description:              "Complete Season 25 challenges to unlock exclusive rewards.",
		WidgetURL:                bgSeason,
		DashboardURL:             bgSeason,
	}

	eventFolder := ChallengeFolder{
		CodeName:                 "Event.FrostyFest2026",
		DisplayName:              "Frosty Fest",
		ChallengeID:              0,
		DefaultActiveIndex:       0,
		StartTime:                eventStart,
		EndTime:                  eventEnd,
		ChallengeType:            3,
		ChallengeFolderSort:      2,
		ChallengeIDs:             []int{3001, 3002, 3003, 3004},
		SubFolders:               []ChallengeFolder{},
		SubFolderNames:           "",
		LinkedFolderCodeName:     "",
		ActiveSubFolderStartTime: eventStart,
		ActiveSubFolderEndTime:   eventEnd,
		Description:              "Limited-time Frosty Fest event challenges.",
		WidgetURL:                widgetFrosty,
		DashboardURL:             dashFrosty,
	}

	trainingFolder := ChallengeFolder{
		CodeName:                 "Training",
		DisplayName:              "New Driver Challenges",
		ChallengeID:              0,
		DefaultActiveIndex:       0,
		StartTime:                seasonStart,
		EndTime:                  seasonEnd,
		ChallengeType:            4,
		ChallengeFolderSort:      3,
		ChallengeIDs:             []int{4001, 4002},
		SubFolders:               []ChallengeFolder{},
		SubFolderNames:           "",
		LinkedFolderCodeName:     "",
		ActiveSubFolderStartTime: seasonStart,
		ActiveSubFolderEndTime:   seasonEnd,
		Description:              "Starter training challenges.",
		WidgetURL:                bgNux,
		DashboardURL:             bgNux,
	}

	dashboardFolder := ChallengeFolder{
		CodeName:                 "Dashboard",
		DisplayName:              "Challenges",
		ChallengeID:              0,
		DefaultActiveIndex:       0,
		StartTime:                seasonStart,
		EndTime:                  seasonEnd,
		ChallengeType:            1,
		ChallengeFolderSort:      0,
		ChallengeIDs:             []int{},
		SubFolders:               []ChallengeFolder{},
		SubFolderNames:           "Season25.Weekly,Season25.Season,Event.FrostyFest2026,Training",
		LinkedFolderCodeName:     "",
		ActiveSubFolderStartTime: weekStart,
		ActiveSubFolderEndTime:   weekEnd,
		Description:              "Active Challenges",
		WidgetURL:                widgetWeekly,
		DashboardURL:             bgSeason,
	}

	seasonDashboardFolder := dashboardFolder
	seasonDashboardFolder.CodeName = "Season25.Dashboard"

	folders := []ChallengeFolder{
		dashboardFolder,
		seasonDashboardFolder,
		weeklyFolder,
		seasonFolder,
		seasonStage1,
		eventFolder,
		trainingFolder,
	}

	return ChallengesState{
		Challenges: challenges,
		Folders:    folders,
		Progress:   make(map[string]map[int]*ChallengeProgress),
	}
}

func (s *Store) ensurePlayerChallengeProgressLocked(accountID string) map[int]*ChallengeProgress {
	if s.Challenges.Progress == nil {
		s.Challenges.Progress = make(map[string]map[int]*ChallengeProgress)
	}
	if accountID == "" {
		accountID = s.Profile.AccountID
	}
	pm, ok := s.Challenges.Progress[accountID]
	if ok && len(pm) > 0 {
		return pm
	}
	pm = make(map[int]*ChallengeProgress, len(s.Challenges.Challenges))
	resetTime := time.Now().UTC().Add(7 * 24 * time.Hour).Unix()

	for _, ch := range s.Challenges.Challenges {
		reqCount := 1
		if len(ch.Requirements) > 0 && ch.Requirements[0].RequiredCount > 0 {
			reqCount = ch.Requirements[0].RequiredCount
		}
		progCount := 0
		complete := false
		rewardsAvail := false
		completeCount := 0

		switch ch.Id {
		case 1001:
			progCount = reqCount
			complete = true
			rewardsAvail = true
			completeCount = 1
		case 1002:
			progCount = 2
		case 2001:
			progCount = 4
		case 3001:
			progCount = reqCount
			complete = true
			rewardsAvail = true
			completeCount = 1
		case 4001, 4002:
			progCount = reqCount
			complete = true
			rewardsAvail = false
			completeCount = 1
		}

		pm[ch.Id] = &ChallengeProgress{
			Id:                   ch.Id,
			IsHidden:             false,
			CompleteCount:        completeCount,
			NotifyCompleted:      rewardsAvail,
			NotifyAvailable:      false,
			NotifyNewInfo:        rewardsAvail,
			RewardsAvailable:     rewardsAvail,
			Complete:             complete,
			ProgressResetTimeUTC: resetTime,
			RequirementProgress: []ChallengeRequirementProgress{
				{
					ProgressCount:  progCount,
					ProgressChange: 0,
				},
			},
		}
	}
	s.Challenges.Progress[accountID] = pm
	return pm
}

func (s *Store) GetChallengeProgressLocked(accountID string, ids []int) []ChallengeProgress {
	pm := s.ensurePlayerChallengeProgressLocked(accountID)
	out := make([]ChallengeProgress, 0, len(pm))
	if len(ids) == 0 {
		for _, ch := range s.Challenges.Challenges {
			if p, ok := pm[ch.Id]; ok {
				out = append(out, *p)
			}
		}
		return out
	}
	for _, id := range ids {
		if p, ok := pm[id]; ok {
			out = append(out, *p)
		}
	}
	return out
}

func (s *Store) ClaimChallengeRewardLocked(accountID string, challengeID int) (ChallengeProgress, []ProductItem, int) {
	pm := s.ensurePlayerChallengeProgressLocked(accountID)
	var def *ChallengeDefault
	for i := range s.Challenges.Challenges {
		if s.Challenges.Challenges[i].Id == challengeID {
			def = &s.Challenges.Challenges[i]
			break
		}
	}
	prog, ok := pm[challengeID]
	if !ok {
		prog = &ChallengeProgress{
			Id:                  challengeID,
			Complete:            true,
			CompleteCount:       1,
			RequirementProgress: []ChallengeRequirementProgress{{ProgressCount: 1}},
		}
		pm[challengeID] = prog
	}

	granted := []ProductItem{}
	xpGranted := 0
	now := time.Now().UTC().Unix()

	if def != nil && def.Rewards != nil {
		xpGranted = def.Rewards.XP
		for _, c := range def.Rewards.Currency {
			if c.CurrencyID == 13 && c.Amount > 0 {
				s.Cosmetics.Credits += c.Amount
			}
		}
		for _, prod := range def.Rewards.Products {
			item := ProductItem{
				ProductID:        prod.ProductID,
				InstanceID:       RandomHex(8),
				Attributes:       prod.Attributes,
				SeriesID:         prod.SeriesID,
				AddedTimestamp:   now,
				UpdatedTimestamp: now,
				TradeHold:        -2,
			}
			s.CustomProducts = append(s.CustomProducts, item)
			granted = append(granted, item)
		}
		if xpGranted >= 20000 && s.RocketPass.Tier < s.RocketPass.MaxTier {
			s.RocketPass.Tier++
		}
	}

	prog.RewardsAvailable = false
	prog.NotifyCompleted = false
	prog.NotifyNewInfo = false
	prog.Complete = true
	if prog.CompleteCount == 0 {
		prog.CompleteCount = 1
	}

	return *prog, granted, xpGranted
}

func (s *Store) SetChallengeProgressLocked(accountID string, challengeID int, count int) ChallengeProgress {
	pm := s.ensurePlayerChallengeProgressLocked(accountID)
	reqCount := 1
	for _, ch := range s.Challenges.Challenges {
		if ch.Id == challengeID && len(ch.Requirements) > 0 && ch.Requirements[0].RequiredCount > 0 {
			reqCount = ch.Requirements[0].RequiredCount
			break
		}
	}
	prog, ok := pm[challengeID]
	if !ok {
		prog = &ChallengeProgress{
			Id:                  challengeID,
			RequirementProgress: []ChallengeRequirementProgress{{}},
		}
		pm[challengeID] = prog
	}
	if len(prog.RequirementProgress) == 0 {
		prog.RequirementProgress = []ChallengeRequirementProgress{{}}
	}
	prev := prog.RequirementProgress[0].ProgressCount
	if count > reqCount {
		count = reqCount
	}
	if count < 0 {
		count = 0
	}
	prog.RequirementProgress[0].ProgressCount = count
	prog.RequirementProgress[0].ProgressChange = count - prev
	if count >= reqCount && !prog.Complete {
		prog.Complete = true
		prog.CompleteCount++
		prog.RewardsAvailable = true
		prog.NotifyCompleted = true
		prog.NotifyNewInfo = true
	}
	return *prog
}

func (s *Store) ClearChallengeNewInfoLocked(accountID string, ids []int) {
	pm := s.ensurePlayerChallengeProgressLocked(accountID)
	if len(ids) == 0 {
		for _, p := range pm {
			p.NotifyNewInfo = false
			p.NotifyAvailable = false
			p.NotifyCompleted = false
		}
		return
	}
	for _, id := range ids {
		if p, ok := pm[id]; ok {
			p.NotifyNewInfo = false
			p.NotifyAvailable = false
			p.NotifyCompleted = false
		}
	}
}

func (s *Store) ResetChallengeProgressLocked(accountID string, challengeID int) {
	pm := s.ensurePlayerChallengeProgressLocked(accountID)
	if challengeID <= 0 {
		delete(s.Challenges.Progress, accountID)
		s.ensurePlayerChallengeProgressLocked(accountID)
		return
	}
	if p, ok := pm[challengeID]; ok {
		p.Complete = false
		p.CompleteCount = 0
		p.RewardsAvailable = false
		p.NotifyCompleted = false
		p.NotifyNewInfo = false
		for i := range p.RequirementProgress {
			p.RequirementProgress[i].ProgressCount = 0
			p.RequirementProgress[i].ProgressChange = 0
		}
	}
}
