# Redirect / hook rework

Redirect
- Host rules match whole domain labels (`xol.epicgames.com` no longer matches `ol.epicgames.com`).
- `redirectMode`: `default` (hosts only, like the reference lib), `hybrid`, `dev`, `all`. Paths no longer redirect unrelated hosts in default mode.
- Requests already aimed at the backend are never redirected again. Bare host / query-only urls get a `/`.
- The new url is built in our own heap block, so the redirect works even if FMemory::Realloc isn't found.
- SetURL vtable slot is detected, and every redirect is read back (GetURL) until proven; wrong slot -> next candidate.

ProcessRequest hook
- RedirectRequest is SEH guarded, faults are logged and after 5 the vtable redirect of that module switches itself off.
- The original ProcessRequest always runs. Original pointer is set before the vtable slot is written.
- Mem-leak patch applied after the 5th request (as in the reference), not at start-up.
- Module-aware patchfinder, no writes to a shared ImageBase from the init thread, no thread_local.

curl_easy_setopt hook
- Only exact function starts (.pdata) with the variadic prologue AND the curl_easy_setopt fingerprint; curl_multi_setopt (CURLMOPT_SOCKETDATA == 10002) is no longer hooked.
- Whole-instruction trampoline (Zydis), threads frozen while patching, stub memory never freed, no thread_local.
- Only values shaped like `scheme://` are touched.
- Curl hooks are removed only after the vtable redirect was verified; otherwise they stay.

CrashReporter (CrashReporter/Public+Private)
- Port of the supplied reporter: first-chance recorder + top-level filter, log in NihonCrash.log next to the dll.
- No heap / CreateFile / DbgHelp at fault time, no clipboard, stack walked on a context copy, last hook stage printed.
- Options: `crashReporter`, `logFile`, `redirectMode` (config.json or `-nihon:key=value`).

UEFN open Frontend
- Everything is found at run time (no signatures in config): the "ERROR: The map '%s' does not exist." xref leads to the open handler,
  up to 3 callers above it to the first function that sits in a vtable (UEngine::Exec), and GEngine is the global pointer whose object's
  vtable carries that slot.
- After the first redirected request (+ `delayMs`) it calls Exec(GEngine, nullptr, L"open <map>", fake output device). Config: `uefn.openFrontend.enabled/map/delayMs`.
