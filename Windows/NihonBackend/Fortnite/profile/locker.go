package profile

import (
	"fmt"
	"strings"

	"nihon/backend/Fortnite/config"
)

var DefaultCosmetics = []string{
	// Characters (Skins)
	"AthenaCharacter:CID_028_Athena_Commando_F",                   // Renegade Raider
	"AthenaCharacter:CID_035_Athena_Commando_M_Medieval",          // Black Knight
	"AthenaCharacter:CID_039_Athena_Commando_F_Disco",             // Sparkle Specialist
	"AthenaCharacter:CID_029_Athena_Commando_F_Halloween",         // Ghoul Trooper
	"AthenaCharacter:CID_030_Athena_Commando_M_Halloween",         // Skull Trooper
	"AthenaCharacter:CID_175_Athena_Commando_M_Celestial",         // Galaxy
	"AthenaCharacter:CID_313_Athena_Commando_M_KpopFashion",       // IKONIK
	"AthenaCharacter:CID_342_Athena_Commando_M_StreetRacerMetallic", // Honor Guard
	"AthenaCharacter:CID_371_Athena_Commando_F_SpeedDial",         // Aura
	"AthenaCharacter:CID_434_Athena_Commando_F_StealthHonor",      // Wonder
	"AthenaCharacter:CID_516_Athena_Commando_M_BlackWidowRogue",   // Focus / Rogue
	"AthenaCharacter:CID_520_Athena_Commando_F_PaddedArmor",       // Crystal
	"AthenaCharacter:CID_694_Athena_Commando_M_CatBurglar",        // Midas
	"AthenaCharacter:CID_703_Athena_Commando_M_Cyclone",           // Travis Scott
	"AthenaCharacter:CID_757_Athena_Commando_F_WildCat",           // Wildcat
	"AthenaCharacter:CID_116_Athena_Commando_M_CarbideBlack",      // Omega
	"AthenaCharacter:CID_162_Athena_Commando_F_StreetRacer",       // Redline
	"AthenaCharacter:CID_242_Athena_Commando_F_Bullseye",          // Bullseye
	"AthenaCharacter:CID_286_Athena_Commando_F_NeonCat",           // Lynx
	"AthenaCharacter:CID_349_Athena_Commando_M_Banana",            // Peely
	"AthenaCharacter:CID_441_Athena_Commando_F_CyberScavengerBlue",// Neo Versa
	"AthenaCharacter:CID_605_Athena_Commando_M_TourBus",           // Ninja
	"AthenaCharacter:CID_748_Athena_Commando_F_Hitman",            // Siren
	"AthenaCharacter:CID_A_272_Athena_Commando_F_Prime",           // Spider-Gwen / Prime
	"AthenaCharacter:Character_HeadhunterStar",                    // Modern Ch5+ format
	"AthenaCharacter:Character_Peely",

	// Backpacks
	"AthenaBackpack:BID_004_BlackKnight",
	"AthenaBackpack:BID_029_RetroGrey",
	"AthenaBackpack:BID_055_PSBurnout",
	"AthenaBackpack:BID_103_Clawed",
	"AthenaBackpack:BID_138_Celestial",
	"AthenaBackpack:BID_224_KpopFashion",
	"AthenaBackpack:BID_448_CatBurglar",
	"AthenaBackpack:BID_482_Cyclone",
	"AthenaBackpack:BID_604_WildCat",

	// Pickaxes
	"AthenaPickaxe:DefaultPickaxe",
	"AthenaPickaxe:Pickaxe_ID_013_Teslacoil",      // AC/DC
	"AthenaPickaxe:Pickaxe_ID_015_HolidayCandyCane",// Candy Axe
	"AthenaPickaxe:Pickaxe_ID_029_AssassinSuit",   // Trusty No. 2
	"AthenaPickaxe:Pickaxe_ID_039_TacticalBlack",  // Onslaught
	"AthenaPickaxe:Pickaxe_ID_077_CarbideWhite",   // Positron
	"AthenaPickaxe:Pickaxe_ID_116_Celestial",      // Stellar Axe
	"AthenaPickaxe:Pickaxe_ID_153_RoseLeader",     // Vision
	"AthenaPickaxe:Pickaxe_ID_178_SpeedDial",      // Gold Digger
	"AthenaPickaxe:Pickaxe_ID_234_Minty",          // Merry Mint Axe
	"AthenaPickaxe:Pickaxe_ID_294_Candycorn",      // Star Wand
	"AthenaPickaxe:Pickaxe_ID_376_FNCS",           // Axe of Champions
	"AthenaPickaxe:Pickaxe_ID_398_WildCat",        // Electri-claw
	"AthenaPickaxe:Pickaxe_Lockjaw",               // Leviathan Axe

	// Gliders
	"AthenaGlider:DefaultGlider",
	"AthenaGlider:Glider_ID_001",                  // Aerial Assault One
	"AthenaGlider:Glider_ID_015_Brite",            // Rainbow Rider
	"AthenaGlider:Glider_ID_056_Carbide",          // Intrepid
	"AthenaGlider:Glider_ID_090_Celestial",        // Discovery
	"AthenaGlider:Glider_ID_137_StreetOps",        // Mako / Umbrella
	"AthenaGlider:Solo_Umbrella",
	"AthenaGlider:Umbrella_Season_02",
	"AthenaGlider:Umbrella_Season_04",
	"AthenaGlider:Umbrella_Season_07",
	"AthenaGlider:Umbrella_Season_10",

	// Contrails
	"AthenaSkyDiveContrail:Trails_ID_001_Rainbow",
	"AthenaSkyDiveContrail:Trails_ID_019_Flames",
	"AthenaSkyDiveContrail:Trails_ID_036_Celestial",
	"AthenaSkyDiveContrail:Trails_ID_059_Midas",

	// Emotes / Dances
	"AthenaDance:EID_DanceMoves",
	"AthenaDance:EID_Floss",
	"AthenaDance:EID_TakeTheL",
	"AthenaDance:EID_Fresh",
	"AthenaDance:EID_ElectroShuffle",
	"AthenaDance:EID_BoogieDown",
	"AthenaDance:EID_KPopDance03",        // Scenario
	"AthenaDance:EID_Hype",
	"AthenaDance:EID_OrangeJustice",
	"AthenaDance:EID_Laugh",              // Laugh It Up
	"AthenaDance:EID_Griddy",             // Get Griddy
	"AthenaDance:EID_StarPower",
	"AthenaDance:EID_TrueHeart",
	"AthenaDance:EID_Worm",
	"AthenaDance:EID_BestMates",
	"AthenaDance:EID_InfiniteDab",
	"AthenaDance:EID_BillyBounce",

	// Wraps
	"AthenaItemWrap:Wrap_001_Festive",
	"AthenaItemWrap:Wrap_013_Black",
	"AthenaItemWrap:Wrap_036_Celestial",
	"AthenaItemWrap:Wrap_085_Midas",
	"AthenaItemWrap:Wrap_121_Neon",

	// Loading Screens
	"AthenaLoadingScreen:LSID_001_Default",
	"AthenaLoadingScreen:LSID_035_Raptor",
	"AthenaLoadingScreen:LSID_115_SeasonX",

	// Music Packs
	"AthenaMusicPack:MusicPack_000_Default",
	"AthenaMusicPack:MusicPack_001_OG",
	"AthenaMusicPack:MusicPack_015_OGClassic",
	"AthenaMusicPack:MusicPack_038_Coral",

	// Banners
	"HomebaseBannerIcon:StandardBanner1",
	"HomebaseBannerIcon:StandardBanner2",
	"HomebaseBannerIcon:StandardBanner15",
	"HomebaseBannerIcon:BRSeason01",
	"HomebaseBannerIcon:BRSeason02",
	"HomebaseBannerIcon:FoundersBanner1",
	"HomebaseBannerColor:DefaultColor1",
	"HomebaseBannerColor:DefaultColor2",
	"HomebaseBannerColor:DefaultColor6",
	"HomebaseBannerColor:DefaultColor15",
	"HomebaseBannerColor:DefaultColor22",
}

func NewDefaultAccount(accountID, displayName string) *Account {
	if accountID == "" {
		accountID = config.DefaultAccountID
	}
	if displayName == "" {
		displayName = config.DefaultDisplayName
	}
	acc := &Account{
		AccountID:         accountID,
		DisplayName:       displayName,
		Email:             strings.ToLower(strings.ReplaceAll(displayName, " ", "")) + "@nihon.local",
		ProductUserID:     DeterministicPUID(accountID),
		Country:           "US",
		PreferredLanguage: "en",
		VBucks:            config.DefaultVBucks,
		Level:             config.DefaultLevel,
		XP:                250000,
		BattleStars:       config.DefaultBattleStars,
		GoldBars:          config.DefaultGoldBars,
		CrownWins:         42,
		AffiliateName:     "Nihon",
		MtxPlatform:       "EpicPC",
		ReceiveGifts:      true,
		MatchmakingReg:    "EU",
		AthenaRev:         1,
		CommonCoreRev:     1,
		CommonPublicRev:   1,
		CampaignRev:       1,
		ActiveLoadoutID:   "sandbox_loadout",
		Loadouts: map[string]*LockerLoadout{
			"sandbox_loadout": defaultLockerLoadout("Nihon Loadout"),
		},
		LoadoutOrder: []string{"sandbox_loadout"},
		Items:        make(map[string]*CosmeticItemState),
		FavoriteIslands: []string{
			"playlist_defaultsolo",
			"playlist_nobuildbr_solo",
		},
		RecentIslands: []string{
			"playlist_defaultsolo",
		},
		UserSettingsBlob: make(map[string]string),
	}
	EnsureDefaultCosmetics(acc)
	return acc
}

func defaultLockerLoadout(name string) *LockerLoadout {
	return &LockerLoadout{
		Name:        name,
		BannerIcon:  "StandardBanner1",
		BannerColor: "DefaultColor1",
		Slots: map[string][]string{
			"Character":       {"AthenaCharacter:CID_028_Athena_Commando_F"},
			"Backpack":        {"AthenaBackpack:BID_004_BlackKnight"},
			"Pickaxe":         {"AthenaPickaxe:Pickaxe_ID_294_Candycorn"},
			"Glider":          {"AthenaGlider:Solo_Umbrella"},
			"SkyDiveContrail": {"AthenaSkyDiveContrail:Trails_ID_001_Rainbow"},
			"Dance": {
				"AthenaDance:EID_Floss",
				"AthenaDance:EID_TakeTheL",
				"AthenaDance:EID_KPopDance03",
				"AthenaDance:EID_Laugh",
				"AthenaDance:EID_Griddy",
				"AthenaDance:EID_DanceMoves",
			},
			"ItemWrap": {
				"AthenaItemWrap:Wrap_013_Black",
				"AthenaItemWrap:Wrap_013_Black",
				"AthenaItemWrap:Wrap_013_Black",
				"AthenaItemWrap:Wrap_013_Black",
				"AthenaItemWrap:Wrap_013_Black",
				"AthenaItemWrap:Wrap_013_Black",
				"AthenaItemWrap:Wrap_013_Black",
			},
			"LoadingScreen": {"AthenaLoadingScreen:LSID_001_Default"},
			"MusicPack":     {"AthenaMusicPack:MusicPack_001_OG"},
		},
		ActiveVariant: make(map[string][]VariantEntry),
	}
}

func EnsureDefaultCosmetics(acc *Account) {
	if acc.Items == nil {
		acc.Items = make(map[string]*CosmeticItemState)
	}
	if acc.Loadouts == nil || len(acc.Loadouts) == 0 {
		acc.Loadouts = map[string]*LockerLoadout{
			"sandbox_loadout": defaultLockerLoadout("Nihon Loadout"),
		}
		acc.ActiveLoadoutID = "sandbox_loadout"
		acc.LoadoutOrder = []string{"sandbox_loadout"}
	}
	if acc.ActiveLoadoutID == "" {
		acc.ActiveLoadoutID = "sandbox_loadout"
	}
	if _, ok := acc.Loadouts[acc.ActiveLoadoutID]; !ok {
		acc.Loadouts[acc.ActiveLoadoutID] = defaultLockerLoadout("Nihon Loadout")
	}
	if acc.UserSettingsBlob == nil {
		acc.UserSettingsBlob = make(map[string]string)
	}
	for _, tid := range DefaultCosmetics {
		if _, exists := acc.Items[tid]; !exists {
			acc.Items[tid] = &CosmeticItemState{
				TemplateID: tid,
				Seen:       true,
			}
		}
	}
}

func (acc *Account) ActiveLoadout() *LockerLoadout {
	EnsureDefaultCosmetics(acc)
	return acc.Loadouts[acc.ActiveLoadoutID]
}

func (acc *Account) EnsureItem(itemID string) *CosmeticItemState {
	if itemID == "" {
		return nil
	}
	if st, ok := acc.Items[itemID]; ok {
		return st
	}
	st := &CosmeticItemState{
		TemplateID: itemID,
		Seen:       true,
	}
	acc.Items[itemID] = st
	return st
}

func (acc *Account) SetLockerSlot(lockerItemID, category, itemToSlot string, slotIndex int, variants []VariantEntry) {
	EnsureDefaultCosmetics(acc)
	loadout := acc.Loadouts[lockerItemID]
	if loadout == nil {
		loadout = acc.ActiveLoadout()
	}
	if loadout.Slots == nil {
		loadout.Slots = make(map[string][]string)
	}
	if itemToSlot != "" {
		acc.EnsureItem(itemToSlot)
	}

	switch category {
	case "Dance":
		slots := loadout.Slots["Dance"]
		for len(slots) < 6 {
			slots = append(slots, "")
		}
		if slotIndex < 0 {
			for i := range slots {
				slots[i] = itemToSlot
			}
		} else if slotIndex < len(slots) {
			slots[slotIndex] = itemToSlot
		}
		loadout.Slots["Dance"] = slots
	case "ItemWrap":
		slots := loadout.Slots["ItemWrap"]
		for len(slots) < 7 {
			slots = append(slots, "")
		}
		if slotIndex < 0 {
			for i := range slots {
				slots[i] = itemToSlot
			}
		} else if slotIndex < len(slots) {
			slots[slotIndex] = itemToSlot
		}
		loadout.Slots["ItemWrap"] = slots
	default:
		loadout.Slots[category] = []string{itemToSlot}
	}

	if len(variants) > 0 && itemToSlot != "" {
		st := acc.EnsureItem(itemToSlot)
		for _, v := range variants {
			updated := false
			for i := range st.Variants {
				if strings.EqualFold(st.Variants[i].Channel, v.Channel) {
					st.Variants[i].Active = v.Active
					updated = true
					break
				}
			}
			if !updated {
				st.Variants = append(st.Variants, v)
			}
		}
		if loadout.ActiveVariant == nil {
			loadout.ActiveVariant = make(map[string][]VariantEntry)
		}
		loadout.ActiveVariant[category] = variants
	}
}

func (acc *Account) CopyLoadout(sourceIndex, targetIndex int, optName string) string {
	EnsureDefaultCosmetics(acc)
	srcID := acc.loadoutIDForIndex(sourceIndex)
	src := acc.Loadouts[srcID]
	if src == nil {
		src = acc.ActiveLoadout()
	}
	dstID := acc.loadoutIDForIndex(targetIndex)
	cloned := &LockerLoadout{
		Name:          src.Name,
		BannerIcon:    src.BannerIcon,
		BannerColor:   src.BannerColor,
		Slots:         make(map[string][]string, len(src.Slots)),
		ActiveVariant: make(map[string][]VariantEntry, len(src.ActiveVariant)),
	}
	if optName != "" {
		cloned.Name = optName
	}
	for k, v := range src.Slots {
		cp := make([]string, len(v))
		copy(cp, v)
		cloned.Slots[k] = cp
	}
	for k, v := range src.ActiveVariant {
		cp := make([]VariantEntry, len(v))
		copy(cp, v)
		cloned.ActiveVariant[k] = cp
	}
	acc.Loadouts[dstID] = cloned
	found := false
	for _, id := range acc.LoadoutOrder {
		if id == dstID {
			found = true
			break
		}
	}
	if !found {
		acc.LoadoutOrder = append(acc.LoadoutOrder, dstID)
	}
	return dstID
}

func (acc *Account) DeleteLoadout(index int) {
	if index <= 0 {
		return
	}
	id := acc.loadoutIDForIndex(index)
	delete(acc.Loadouts, id)
	next := make([]string, 0, len(acc.LoadoutOrder))
	for _, existing := range acc.LoadoutOrder {
		if existing != id {
			next = append(next, existing)
		}
	}
	acc.LoadoutOrder = next
}

func (acc *Account) loadoutIDForIndex(idx int) string {
	if idx <= 0 {
		return "sandbox_loadout"
	}
	return fmt.Sprintf("nihon_preset_%d", idx)
}
