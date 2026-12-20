package responses

import (
	"crypto/hmac"
	"crypto/sha256"
	"encoding/base64"
	"encoding/json"
	"net/http"
	"strconv"
	"time"

	"nihon/backend/RocketLeague/config"
)

func WriteJSON(w http.ResponseWriter, status int, payload any) {
	w.Header().Set("Content-Type", "application/json")
	w.WriteHeader(status)
	_ = json.NewEncoder(w).Encode(payload)
}

func SignPsyNetResponse(psyTime string, body []byte) string {
	mac := hmac.New(sha256.New, []byte(config.PsyResponseKey))
	mac.Write([]byte(psyTime))
	mac.Write([]byte("-"))
	mac.Write(body)
	return base64.StdEncoding.EncodeToString(mac.Sum(nil))
}

func WriteSignedPsyNetJSON(w http.ResponseWriter, status int, payload any) {
	body, err := json.Marshal(payload)
	if err != nil {
		w.WriteHeader(http.StatusInternalServerError)
		return
	}
	psyTime := strconv.FormatInt(time.Now().UTC().Unix(), 10)
	w.Header().Set("Content-Type", "application/json")
	w.Header().Set("PsyTime", psyTime)
	w.Header().Set("PsySig", SignPsyNetResponse(psyTime, body))
	w.WriteHeader(status)
	_, _ = w.Write(body)
}
