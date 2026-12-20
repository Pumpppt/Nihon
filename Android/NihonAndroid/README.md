# NihonAndroid

Universal Android ARM64 (`arm64-v8a`) Fortnite redirect combining features from **Midnight-Android**, **Moonwave-Android**, and **NihonRedirect** with **zero hardcoded offsets**.

## Features

- **Automatic ARM64 / ELF64 Patchfinder (No Hardcoded Offsets)**:
  - Dynamically parses loaded ELF64 shared objects (`libUnreal.so`, `libUE4.so`, `libEOSSDK.so`, `libEOSSDK-Android-Shipping.so`) via `dl_iterate_phdr`, `PT_GNU_EH_FRAME` (`.eh_frame_hdr` / `.eh_frame`), and `PT_GNU_RELRO`.
  - Automatically finds `curl_easy_setopt` (via `dlsym` / `DobbySymbolResolver` on 5.21–18.30, or `CURLOPT_URL` / `CURLE_BAD_FUNCTION_ARGUMENT` ARM64 scan on stripped 18.40+ and EOS builds).
  - Automatically finds `FCurlHttpRequest::ProcessRequest` in both Unreal (`libUnreal.so` / `libUE4.so`) and EOS (`libEOSSDK.so`) via string-reference `ADRP+ADD` / `ADRP+LDR` / `ADR` decoding.
  - Automatically discovers `GetURL` member offset (via vtable getter disassembly + live `FString` runtime scan fallback) and self-verifies `SetURL` vtable slots by read-back.
- **CurlFallback -> ProcessRequest Handoff (NihonRedirect strategy)**:
  - Installs `curl_easy_setopt` hooks **first** on both Game and EOS modules so zero early startup requests escape.
  - Searches for and hooks `ProcessRequest` via Dobby.
  - Once `ProcessRequest` verifies `SetURL` on the first redirected request, automatically undoes the `curl_easy_setopt` hooks via `DobbyDestroy` (or keeps SSL bypass active if `bypassSsl` is enabled).
- **Full Redirection & Config Engine**:
  - Modes: `default` (whole-label host matching), `hybrid` (path prefix), `dev` (dev path subset), `all`.
  - Loop prevention (never re-redirects requests already targeting the configured backend).
  - Runtime `config.json` / `nihon_config.json` + `-nihon:key=value` `UE4CommandLine.txt` overrides, with compiled defaults in `Engine/Options.h`.
  - Optional `bypassSsl` (`CURLOPT_SSL_VERIFYPEER` / `CURLOPT_SSL_VERIFYHOST`), `NihonRedirect.log` + logcat (`tag: nihon`), POSIX `CrashReporter` (`NihonCrash.log`), and Moonwave-compatible **Partyhub JNI exports**.

## Building `libnihon.so`

1. Edit defaults in `Engine/Options.h` (such as `BackendUrl`, `LoginUrl`, `RegisterUrl`, `BypassSsl`) if you want baked-in values without deploying a `config.json`.
2. Ensure `ANDROID_HOME` points to your Android SDK containing `ndk/<version>`.
3. Run `build.bat` (Windows) or `./build.sh` (Linux/macOS).
4. Output binary: `libs/arm64-v8a/libnihon.so`.

## How to Integrate into the Fortnite APK

### 1. Prerequisites
- **JDK 21** (installed at `%LOCALAPPDATA%\Android\jdk-21\jdk-21.0.13.1+2`)
- **apktool** (`apktool.jar`)
- **uber-apk-signer** (`uber-apk-signer.jar`)

### 2. Decompile the Fortnite APK
```bash
java -jar apktool.jar d fortnite.apk -o ./Fortnite
```

### 3. Copy `libnihon.so`
Copy `libs/arm64-v8a/libnihon.so` into:
```
./Fortnite/lib/arm64-v8a/libnihon.so
```
*(Note: Some older apktool versions or APK layouts use `lib/arm64-v8a` — always match the folder where `libUE4.so` or `libUnreal.so` already lives.)*

Because `libnihon.so` is built with `c++_static`, you do **not** need `libc++_shared.so`.

### 4. Load `libnihon.so` in `GameActivity.smali`
Locate `GameActivity.smali` inside `./Fortnite/smali*/com/epicgames/ue4/GameActivity.smali` (on UE5 / newer builds: `com/epicgames/unreal/GameActivity.smali`, and it may be in `smali_classes2` or `smali_classes3`).

Find `.method public onCreate(Landroid/os/Bundle;)V` and load `"nihon"` at the top of `onCreate` (if `.locals` is `0`, increase it to at least `1`; typically it already has `.locals 11` or similar):
```smali
.method public onCreate(Landroid/os/Bundle;)V
    .locals 11

    const-string v0, "nihon"
    invoke-static {v0}, Ljava/lang/System;->loadLibrary(Ljava/lang/String;)V
```

*(Optional, for Chapter 1 / older builds on newer phones)* Bypass minimum device hardware checks in `processSystemInfo`:
```smali
.method private processSystemInfo(Ljava/lang/String;Ljava/lang/String;)Z
    .locals 29

    const/4 v0, 0x1
    return v0
```

### 5. Update `AndroidManifest.xml`
- For **Android 14+** compatibility on older APKs:
  ```xml
  <uses-sdk android:minSdkVersion="21" android:targetSdkVersion="24" />
  ```
- If your backend uses plain `http://` (and for Partyhub WebView/Java calls on Android 9+), add `android:usesCleartextTraffic="true"` on the `<application ...>` tag:
  ```xml
  <application android:usesCleartextTraffic="true" ...>
  ```

### 6. Optional: Partyhub Smali Support
If patching Partyhub URLs via JNI, add `Partyhub.smali` (either `com/nihon/android/Partyhub` or Moonwave-compatible `com/razer/moonwave/Partyhub`):
```smali
.class public Lcom/nihon/android/Partyhub;
.super Ljava/lang/Object;

.method public constructor <init>()V
    .locals 0
    invoke-direct {p0}, Ljava/lang/Object;-><init>()V
    return-void
.end method

.method public static native getLoginUrl()Ljava/lang/String;
.end method

.method public static native getRegisterUrl()Ljava/lang/String;
.end method

.method public static native getGraphqlUrl()Ljava/lang/String;
.end method
```

### 7. Optional: Runtime `config.json` (No Rebuild Needed)
Instead of recompiling `libnihon.so` to change backend IP/mode, push `config.json` to the device:
```bash
adb push config.json /sdcard/Android/data/com.epicgames.fortnite/files/nihon_config.json
```
Logs are written to `logcat` (`adb logcat -s nihon`) and `<app files>/NihonRedirect.log` (crashes in `<app files>/NihonCrash.log`).

### 8. Rebuild & Sign the APK
```bash
java -jar apktool.jar b ./Fortnite -o fortnite_modded.apk
java -jar uber-apk-signer.jar --apks fortnite_modded.apk
```
Install the resulting `fortnite_modded-aligned-debugSigned.apk` onto your Android device:
```bash
adb install -r fortnite_modded-aligned-debugSigned.apk
```

