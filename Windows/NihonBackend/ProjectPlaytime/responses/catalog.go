package responses

type EndpointDef struct {
	Method      string
	Path        string
	Service     string
	Description string
}

func EndpointsCatalog() []EndpointDef {
	return []EndpointDef{
		{Method: "GET", Path: "/health", Service: "ProjectPlaytime", Description: "Backend health check"},
		{Method: "POST", Path: "/users", Service: "ProjectPlaytime", Description: "Create or ensure user"},
		{Method: "GET", Path: "/users/wallets", Service: "ProjectPlaytime", Description: "Playcoins and tickets balance"},
		{Method: "GET", Path: "/users/inventory", Service: "ProjectPlaytime", Description: "Owned cosmetic inventory"},
		{Method: "POST", Path: "/users/inventory/item/{id}", Service: "ProjectPlaytime", Description: "Buy or claim cosmetic item"},
		{Method: "POST", Path: "/users/inventory/toy-box", Service: "ProjectPlaytime", Description: "Purchase premium Toy Box"},
		{Method: "POST", Path: "/users/inventory-and-xp", Service: "ProjectPlaytime", Description: "Migrate Steam inventory and XP"},
		{Method: "GET", Path: "/users/level", Service: "ProjectPlaytime", Description: "Current level, XP, and Toy Box state"},
		{Method: "POST", Path: "/users/level", Service: "ProjectPlaytime", Description: "Purchase Toy Box levels"},
		{Method: "GET", Path: "/users/perks", Service: "ProjectPlaytime", Description: "Owned survivor/monster perks"},
		{Method: "POST", Path: "/users/perks/{id}", Service: "ProjectPlaytime", Description: "Purchase or upgrade perk"},
		{Method: "GET", Path: "/users/rewards", Service: "ProjectPlaytime", Description: "Claimable user rewards"},
		{Method: "PUT", Path: "/users/daily-login-rewards", Service: "ProjectPlaytime", Description: "Daily login reward streak"},
		{Method: "GET", Path: "/users/penalties", Service: "ProjectPlaytime", Description: "Host quit penalty timer"},
		{Method: "POST", Path: "/users/matches/{id}/summary", Service: "ProjectPlaytime", Description: "Submit match XP and tickets"},
		{Method: "POST", Path: "/users/matches/{id}/host-quit-penalty", Service: "ProjectPlaytime", Description: "Submit host quit penalty"},
		{Method: "POST", Path: "/users/purchases/steam", Service: "ProjectPlaytime", Description: "Initialize Steam microtransaction"},
		{Method: "POST", Path: "/users/purchases/steam/{orderId}", Service: "ProjectPlaytime", Description: "Finalize Steam microtransaction"},
		{Method: "GET", Path: "/toy-boxes/current", Service: "ProjectPlaytime", Description: "Active Toy Box season metadata"},
		{Method: "GET", Path: "/shoppy", Service: "ProjectPlaytime", Description: "Shoppy featured, bundle, and sale sets"},
	}
}
