# Nihon

Unified private server stack for **Fortnite** and **Rocket League**.

---

## Backend

Located in [`Windows/NihonBackend`](Windows/NihonBackend).

Single Go binary serving both **Fortnite** and **Rocket League** simultaneously on port `5595`, with a built-in web dashboard at `http://127.0.0.1:5595`.

| Module | Path | Description |
| :--- | :--- | :--- |
| **Core Server & Dashboard** | `Windows/NihonBackend/main.go` | Unified HTTP/WebSocket runtime, embedded dashboard UI, live request logging |
| **Fortnite Backend** | `Windows/NihonBackend/Fortnite/` | Fortnite MCP / account / storefront / matchmaking routes & responses |
| **Rocket League Backend** | `Windows/NihonBackend/RocketLeague/` | PsyNet RPC, EOS OAuth/Friends/Presence/STOMP, Parties, Chat, Club, Inventory, Randomized Item Shop & Rocket Pass |

---

## Gameserver

Located in [`Windows/NihonGameserver`](Windows/NihonGameserver).

| Component | Target | Path | Description |
| :--- | :--- | :--- | :--- |
| **Nihon (RL Gameserver)** | `Nihon.dll` | `Windows/NihonGameserver/RocketLeague/Nihon/` | Dedicated-style UE3 Rocket League gameserver DLL with Dear ImGui panel, dynamic Arena/Playlist/Mutator discovery from SDK & cooked maps, `MatchType_Public_TA` / `MatchType_PublicRanked_TA` support, `ProcessInternal` anti-forfeit hook, and built-in UE3 `CppSDK` Dumper |
| **NihonClient (RL Client)** | `NihonClient.dll` | `Windows/NihonGameserver/RocketLeague/NihonClient/` | UE3 Console Unlocker (`F8`) with Dear ImGui DX11 overlay, game-sourced autocomplete, and network encryption bypass for direct `open 127.0.0.1` connects |
| **Fortnite Gameserver** | `NihonGameserver` | `Windows/NihonGameserver/Fortnite/` | UE4/UE5 Fortnite gameserver project & ImGui control panel |

---

## Redirect

Located in [`Windows/NihonRedirect`](Windows/NihonRedirect) and [`Android/NihonAndroid`](Android/NihonAndroid).

| Platform | Path | Description |
| :--- | :--- | :--- |
| **Windows** | `Windows/NihonRedirect/` | Hooks `UHttpRequestCurl::ProcessRequest`, WebSockets (`FWebSocket::Connect` / `CreateWebSocket`), and curl fallback to redirect Fortnite & Rocket League traffic to the local Nihon backend |
| **Android** | `Android/NihonAndroid/` | Android NDK / Dobby redirection library for mobile builds |

---

# Unreal Engine Versions by Chapter & Season

## Chapter 1 (Unreal Engine 4)

| Season | Engine Version | GitHub Branch |
| :--- | :--- | :--- |
| **Season 1** | `UE4.16 – 4.19` | [`4.16`](https://github.com/EpicGames/UnrealEngine/tree/4.16) – [`4.19`](https://github.com/EpicGames/UnrealEngine/tree/4.19) |
| **Season 2** | `UE4.19 – 4.20` | [`4.19`](https://github.com/EpicGames/UnrealEngine/tree/4.19) – [`4.20`](https://github.com/EpicGames/UnrealEngine/tree/4.20) |
| **Season 3** | `UE4.20` | [`4.20`](https://github.com/EpicGames/UnrealEngine/tree/4.20) |
| **Season 4** | `UE4.20` | [`4.20`](https://github.com/EpicGames/UnrealEngine/tree/4.20) |
| **Season 5** | `UE4.21` | [`4.21`](https://github.com/EpicGames/UnrealEngine/tree/4.21) |
| **Season 6** | `UE4.21` | [`4.21`](https://github.com/EpicGames/UnrealEngine/tree/4.21) |
| **Season 7** | `UE4.21 – 4.22` | [`4.21`](https://github.com/EpicGames/UnrealEngine/tree/4.21) – [`4.22`](https://github.com/EpicGames/UnrealEngine/tree/4.22) |
| **Season 8** | `UE4.23` | [`4.23`](https://github.com/EpicGames/UnrealEngine/tree/4.23) |
| **Season 9** | `UE4.23` | [`4.23`](https://github.com/EpicGames/UnrealEngine/tree/4.23) |
| **Season 10** | `UE4.24 – 4.23` | [`4.24`](https://github.com/EpicGames/UnrealEngine/tree/4.24) – [`4.23`](https://github.com/EpicGames/UnrealEngine/tree/4.23) |

---

## Chapter 2 (Unreal Engine 4)

| Season | Engine Version | GitHub Branch |
| :--- | :--- | :--- |
| **Season 1** | `UE4.24` | [`4.24`](https://github.com/EpicGames/UnrealEngine/tree/4.24) |
| **Season 2** | `UE4.24` | [`4.24`](https://github.com/EpicGames/UnrealEngine/tree/4.24) |
| **Season 3** | `UE4.26` | [`4.26`](https://github.com/EpicGames/UnrealEngine/tree/4.26) |
| **Season 4** | `UE4.26` | [`4.26`](https://github.com/EpicGames/UnrealEngine/tree/4.26) |
| **Season 5** | `UE4.26` | [`4.26`](https://github.com/EpicGames/UnrealEngine/tree/4.26) |
| **Season 6** | `UE4.26.1` | [`4.26`](https://github.com/EpicGames/UnrealEngine/tree/4.26) *(patch branch not listed)* |
| **Season 7** | `UE4.26.1` | [`4.26`](https://github.com/EpicGames/UnrealEngine/tree/4.26) *(patch branch not listed)* |
| **Season 8** | `UE4.26.1` | [`4.26`](https://github.com/EpicGames/UnrealEngine/tree/4.26) *(patch branch not listed)* |

---

## Chapter 3 (Unreal Engine 5)

| Season | Engine Version | GitHub Branch |
| :--- | :--- | :--- |
| **Season 1** | `UE5.0` | [`5.0`](https://github.com/EpicGames/UnrealEngine/tree/5.0) |
| **Season 2** | `UE5.1` | [`5.1`](https://github.com/EpicGames/UnrealEngine/tree/5.1) |
| **Season 3** | `UE5.1` | [`5.1`](https://github.com/EpicGames/UnrealEngine/tree/5.1) |
| **Season 4** | `UE5.X` | No exact branch (`5.0`–`5.9` active; [`ue5-main`](https://github.com/EpicGames/UnrealEngine/tree/ue5-main)) |

---

## Chapter 4 (Unreal Engine 5)

| Season | Engine Version | GitHub Branch |
| :--- | :--- | :--- |
| **Season 1** | `UE5.1.0` | [`5.1`](https://github.com/EpicGames/UnrealEngine/tree/5.1) *(patch branch not listed)* |
| **Season 2** | `UE5.1.1` | [`5.1`](https://github.com/EpicGames/UnrealEngine/tree/5.1) *(patch branch not listed)* |
| **Season 3** | `UE5.2` | [`5.2`](https://github.com/EpicGames/UnrealEngine/tree/5.2) |
| **Season 4** | `UE5.3` | [`5.3`](https://github.com/EpicGames/UnrealEngine/tree/5.3) |
| **Season OG** | `UE5.4` | [`5.4`](https://github.com/EpicGames/UnrealEngine/tree/5.4) |

---

## Chapter 5 (Unreal Engine 5)

| Season | Engine Version | GitHub Branch |
| :--- | :--- | :--- |
| **Season 1** | `UE5.5` | [`5.5`](https://github.com/EpicGames/UnrealEngine/tree/5.5) |
| **Season 2** | `UE5.5` | [`5.5`](https://github.com/EpicGames/UnrealEngine/tree/5.5) |
| **Season 3** | `UE5.5` | [`5.5`](https://github.com/EpicGames/UnrealEngine/tree/5.5) |
