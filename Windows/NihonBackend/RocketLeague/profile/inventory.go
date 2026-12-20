package profile

import (
	"fmt"
	"time"
)

type ProductItem struct {
	ProductID        int              `json:"ProductID"`
	InstanceID       string           `json:"InstanceID"`
	Attributes       []map[string]any `json:"Attributes"`
	SeriesID         int              `json:"SeriesID"`
	AddedTimestamp   int64            `json:"AddedTimestamp"`
	UpdatedTimestamp int64            `json:"UpdatedTimestamp"`
	TradeHold        int              `json:"TradeHold"`
}

type CurrencyAmount struct {
	ID         int `json:"ID"`
	CurrencyID int `json:"CurrencyID,omitempty"`
	Amount     int `json:"Amount"`
}

func (s *Store) BuildAllProductsLocked() []ProductItem {
	now := time.Now().UTC().Unix()
	if !s.Cosmetics.UnlockAll {
		return s.CustomProducts
	}

	maxID := s.Cosmetics.MaxProductID
	if maxID <= 0 {
		maxID = 12000
	}

	out := make([]ProductItem, 0, maxID+len(s.CustomProducts))
	for pid := 1; pid <= maxID; pid++ {
		out = append(out, ProductItem{
			ProductID:        pid,
			InstanceID:       fmt.Sprintf("%016x", uint64(0x10000000+pid)),
			Attributes:       []map[string]any{},
			SeriesID:         0,
			AddedTimestamp:   now,
			UpdatedTimestamp: now,
			TradeHold:        -2,
		})
	}
	out = append(out, s.CustomProducts...)
	return out
}
