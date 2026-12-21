package config

import _ "embed"

//go:embed sdk_default.json
var SDKDefaultJSON []byte

const (

	DefaultOrgID        = "o-98larctxyhn55kqjq5xjb9wzjl9hf9"
	DefaultProductID    = "e6bcca5b37d0457ca881aec508205542"
	DefaultSandboxID    = "9773aa1aa54f4f7b80e44bef04986cea"
	DefaultDeploymentID = "da32ae9c12ae40e8a112c52e1f17f3ba"
	DefaultClientID     = "xyza7891p5D7s9R6Gm6moTHWGloerp7B"
	DefaultAppID        = "fghi4567OXA1CdeeCuAmUWMhmfiO3EAl"

	WSGUID         = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
	PsyResponseKey = "3b932153785842ac927744b292e40e52"

	CurrencyCredits           = 13
	CurrencyEsportsTokens     = 1
	CurrencyTournamentCredits = 14
	MaxWalletCredits          = 200000

	CurrentRocketPassID        = 31
	CurrentRocketPassStartUnix = 1797267600
	CurrentRocketPassEndUnix   = 1805382000
)

type CosmeticsConfig struct {
	UnlockAll    bool `json:"unlockAll"`
	MaxProductID int  `json:"maxProductId"`
	Credits      int  `json:"credits"`
}

func DefaultCosmeticsConfig() CosmeticsConfig {
	return CosmeticsConfig{
		UnlockAll:    true,
		MaxProductID: 12000,
		Credits:      100000,
	}
}
