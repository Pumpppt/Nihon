package state

import (
	"encoding/json"
	"os"
	"path/filepath"
)

type fileFormat struct {
	PUUID     string              `json:"puuid"`
	MachineID string              `json:"machineId"`
	Profiles  map[string]*Account `json:"profiles"`
	// read from files written by the previous version
	Preferences map[string]map[string]any `json:"preferences,omitempty"`
}

// DataDir is where certificates and save files live.
func DataDir() string {
	base := os.Getenv("LOCALAPPDATA")
	if base == "" {
		base = os.TempDir()
	}
	return filepath.Join(base, "Nihon")
}

// ReadData reads name, falling back to the file name used before.
func ReadData(name, oldName string) ([]byte, error) {
	raw, err := os.ReadFile(filepath.Join(DataDir(), name))
	if err != nil && oldName != "" {
		raw, err = os.ReadFile(filepath.Join(DataDir(), oldName))
	}
	return raw, err
}

func WriteData(name string, v any) {
	raw, err := json.MarshalIndent(v, "", "  ")
	if err != nil {
		return
	}
	_ = os.MkdirAll(DataDir(), 0o755)
	_ = os.WriteFile(filepath.Join(DataDir(), name), raw, 0o600)
}

const (
	stateFile = "valorant-state.json"
	oldState  = "valorant\x5fstate.json"
)

func (s *State) load() {
	raw, err := ReadData(stateFile, oldState)
	if err != nil {
		return
	}
	var f fileFormat
	if json.Unmarshal(raw, &f) != nil {
		return
	}
	s.active, s.machineID = SanitizeID(f.PUUID), SanitizeID(f.MachineID)
	migrated := s.active != f.PUUID || s.machineID != f.MachineID
	for id, a := range f.Profiles {
		if a != nil {
			clean := SanitizeID(id)
			if clean != id {
				migrated = true
			}
			a.PUUID = clean
			a.fill()
			if a.Loadout != nil {
				a.Loadout["Subject"] = clean
			}
			s.profiles[clean] = a
		}
	}
	if a := s.profiles[s.active]; a != nil && len(a.Preferences) == 0 && f.Preferences != nil {
		a.Preferences = f.Preferences
	}
	if migrated {
		s.saveLocked()
	}
}

func (s *State) saveLocked() {
	WriteData(stateFile, fileFormat{PUUID: s.active, MachineID: s.machineID, Profiles: s.profiles})
}
