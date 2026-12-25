// Package catalog serves the cosmetics and contracts stored in responses/catalog.
package catalog

// Protocol identifiers used by the game itself.
const (
	ItemTypeAgents          = "01bb38e1-da47-4e6a-9b3d-945fe4655707"
	ItemTypeContracts       = "f85cb6f7-33e5-4dc8-b609-ec7212301948"
	ItemTypeContractsLegacy = "0381b6a6-e901-4225-a30c-b18afc6d0ad4"
	ItemTypeSprays          = "d5f120f8-ff8c-4aac-92ea-f2b5acbe9475"
	ItemTypeSprayLevels     = "290f8769-97c6-492a-a1a8-caacf3d5b325"
	ItemTypeGunBuddies      = "dd3bf334-87f3-40bd-b043-682a57a8dc3a"
	ItemTypeGunBuddyBase    = "77258665-71d1-4623-bc72-44db9bd5b3b3"
	ItemTypeWeapons         = "51c9eb99-3e6b-4658-801f-a5a7fd64bb9d"
	ItemTypePlayerCards     = "3f296c07-64c3-494c-923b-fe692a4fa1bd"
	ItemTypeSkinLevels      = "e7c63390-eda7-46e0-bb7a-a6abdacd2433"
	ItemTypeSkinChromas     = "3ad1b2b2-acdb-4524-852f-954a76ddae0a"
	ItemTypePlayerTitles    = "de7caa6b-adf7-4588-bbd1-143831e786c6"
	ItemTypeSkins           = "bcef87d6-209b-46c6-8b19-fbe40bd95abc"

	EntitlementTypePermanent = "4e60e748-bce6-4faa-9327-ebbe6089d5fe"

	CurrencyVP        = "85ad13f7-3d1b-5128-9eb2-7cd8ee0b5741"
	CurrencyRadianite = "e59aa87c-4cbf-517a-5983-6e81511be9b7"
	CurrencyKC        = "85ca954a-41f2-ce94-9b45-8ca3dd39a00d"

	ActiveStoryContractID = "e5c5ee7c-ac93-4f3b-8b76-cc7a2c66bf24"
	FeaturedBundleAssetID = "1ba50cf0-46dd-848f-13a9-dc92fb0a3e3b"

	zeroGUID          = "00000000-0000-0000-0000-000000000000"
	storyPremSchedule = "00000000-0000-0000-0000-000000000002"
)

var folders = map[string]string{
	ItemTypeAgents: "agents", ItemTypeWeapons: "weapons", ItemTypeSprays: "sprays", ItemTypeSprayLevels: "spray-levels",
	ItemTypeGunBuddies: "buddies", ItemTypeGunBuddyBase: "buddy-bases", ItemTypePlayerCards: "cards",
	ItemTypeSkins: "skins", ItemTypeSkinLevels: "skin-levels", ItemTypeSkinChromas: "skin-chromas",
	ItemTypePlayerTitles: "titles", ItemTypeContracts: "agent-contracts", ItemTypeContractsLegacy: "agent-contracts",
}
