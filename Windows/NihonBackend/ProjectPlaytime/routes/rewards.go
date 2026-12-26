package routes

import (
	"time"

	"nihon/backend/ProjectPlaytime/state"
)

func handleRewards(q *request) (string, string, bool) {
	switch q.p {
	case "/users/rewards":
		var resp map[string]any
		q.s.WithAccount(q.key, func(a *state.Account) {
			resp = a.RewardsPayload()
		})
		q.send(resp)
		return "GET /users/rewards", "ProjectPlaytime Rewards", true

	case "/users/daily-login-rewards":
		nextReward := time.Now().UTC().Add(24 * time.Hour).UnixMilli()
		var resp map[string]any
		q.s.WithAccount(q.key, func(a *state.Account) {
			isNew := !a.DailyClaimed
			a.DailyClaimed = true
			resp = map[string]any{
				"streak":                      a.DailyStreak,
				"xpReward":                    500,
				"isNewReward":                 isNew,
				"nextRewardInMillisFromEpoch": nextReward,
			}
		})
		q.send(resp)
		return q.r.Method + " /users/daily-login-rewards", "ProjectPlaytime Rewards", true
	}
	return "", "", false
}
