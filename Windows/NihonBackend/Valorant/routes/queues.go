package routes

import (
	"encoding/json"

	"nihon/backend/Valorant/responses"
)

func loadList(name string) (out []any) {
	_ = json.Unmarshal(responses.Load(name), &out)
	return out
}

func (q *request) queueConfigs() {
	queues := loadList("party/queues.json")
	q.send(map[string]any{"EnabledQueues": queues, "Queues": queues})
}

func (q *request) customConfigs() {
	vars := q.s.Vars(q.a, q.r, 0)
	vars["MAPS"], vars["MODES"] = loadList("party/custom-maps.json"), loadList("party/custom-modes.json")
	vars["QUEUES"] = loadList("party/queues.json")
	responses.Write(q.w, 200, "party/custom-configs.json", vars)
}
