**English** | [繁體中文](README.zh-TW.md) | [简体中文](README.zh-CN.md)

# HyperOS Side Slide Prev App

[![Latest Release](https://img.shields.io/github/v/release/KonAyame774/hyperos-side-slide-prev-app)](https://github.com/KonAyame774/hyperos-side-slide-prev-app/releases/latest) [![License: GPL v3](https://img.shields.io/badge/License-GPLv3-blue.svg)](LICENSE)

A **Zygisk Next HyOS Runtime** module for the **HyperOS 4 Rust/Flutter launcher (`com.miui.home`)** that adds a **"Switch to previous app"** option to the **Side-slide and hold** (`側滑停頓叫出功能`) settings menu and switches back to the previous standard app on edge-swipe-and-hold.

<p align="center">
  <img src="assets/demo-mockup.gif" width="420" alt="Side-slide and hold to switch to previous app demo" />
</p>

## Features

- Adds `QuickSwitchLastApp` directly into **System Navigation → Full screen gestures → Shortcuts → Side-slide and hold** (`Settings.Global.SideSlideHold`).
- Automatically localizes the menu entry label:
  - Traditional Chinese (`zh-Hant` / `TW` / `HK` / `MO`): `返回上個應用程式`
  - Simplified Chinese (`zh`): `返回上一个应用`
  - Other locales: `Switch to previous app`
- Reuses HyperOS's native `IntentBall` edge-hold gesture path without waking XiaoAi.
- Triggers crisp haptic feedback upon hold detection and blocks the Back gesture.
- Switches to the previous standard app task upon finger release (`ACTION_UP`), skipping PiP and Freeform windows.
- Does not switch when the gesture is cancelled (`ACTION_CANCEL`) or pulled back toward the screen edge (pull-back-to-cancel).
- **Customizable stepless hold delay (`50~2000 ms`, default `250 ms`)**: replaces HyperOS's ultra-twitchy `50 ms` IntentBall pause threshold with a tunable delay (live zero-reboot reload via `Settings.Global.side_slide_prev_app_delay_ms`) without affecting native XiaoAi or Sidebar timings.
  - Includes a built-in **MIUIX × WebGL2 Liquid Glass offline WebUI** (for KernelSU / KernelSU Next / APatch / KSUWebUI / MMRL) with a 1 ms stepless capsule slider, direct numeric input, quick presets, interactive feel tester, live system version readout, Theme & About sub-pages, and native system back navigation, plus **`action.sh`** preset cycling for Magisk.
- Displays a MIUI 10-style rounded squircle preview of the previous app's icon inside the expanded back-gesture teardrop bubble during hold, with smooth crossfade/pop-in animation and an 8-entry LRU bitmap cache (toggleable live via WebUI or `Settings.Global.side_slide_prev_app_show_icon` `0`/`1`; disabling restores the clean v1.0 stock back-arrow appearance).
  - Full icon loading pipeline supporting MIUI themed icons (`miui_mod_icons`), `TaskDescription` in-memory icons, raster PNG/WebP/JPEG, `<adaptive-icon>`, nested `<inset>`/`<scale>`/`<bitmap>`/`<shape>`/`<layer-list>`/`<selector>`/`<color>`, pure `<vector>` XMLs (rasterized offscreen via `RustCanvas_init_raster` + `Path_*`), and split APKs (`SafeOwnedAssetManager` + `Resources_with_configuration`).
- **[Experimental / Untested]** Attempts to unlock the hidden **Side-slide and hold** menu on HyperOS 4 Rust launcher devices with older XiaoAi (`com.miui.voiceassist`) or Security Center (`com.miui.securitycenter`) APKs by bypassing the `ShortcutKeyWakeUpVersion` / `support_slide_side_hold` meta-data gate and falling back to `com.miui.home`'s `entity_config.xml` (not yet live-tested on old-app devices).
- Protects inline hooks with `mlock()` plus rate-limited GOT-triggered self-healing so Xiaomi UMMS `madvise(MADV_DONTNEED)` cannot silently wipe the injected menu option or gesture hooks.

## How It Works

Because HyperOS 4's `com.miui.home` is forked from `/system_ext/bin/hyos_spawner` (`usap64`, independent of ART/JNI), standard `zygisk/` modules are not injected into it. This module uses Zygisk Next's native **HyOS Runtime API** (`zn_modules.txt` + `ZygiskNextHyosModule`):

1. **Scoped injection**: `zn_modules.txt` loads `libside_slide_prev_app.so` exclusively into `/system_ext/bin/hyos_spawner`, and `onAppSpecialized` filters for `process_name == "com.miui.home"`.
2. **Update-safe symbol resolution**:
   - Hooks `dlopen` / `android_dlopen_ext` on `hyos_spawner`, `libhyper_os_flutter.so`, and `libhyper_os_sys.dylib.so`.
   - Resolves internal Rust functions (`load_app_config`, `read_from_settings`, `start_voice_service`, `IntentBallPauseDetector::reset`, `on_swipe_start`, `on_swipe_process`, `calculate_positions`, `PathArrowProxy::draw`, `BitmapArrowProxy::draw`, `get_resources`) dynamically from `.gnu_debugdata` — falling back to reading and decompressing the embedded ELF inside `base.apk` using `/system/lib64/liblzma.so` (7-Zip `XzUnpacker_*`). No hardcoded offsets or crate hashes.
3. **Settings menu injection**:
   - Inline-hooks `nav_app_config_load_helper::load_app_config` when querying `com.miui.securitycenter` (`SecurityCenterGlobalDock`) and widens `target_entity_types` with `|QuickSwitchLastApp`.
   - PLT-hooks `AXMLParser_*` inside `libapp_launcher.so` to synthesize an `<entity>` entry for `QuickSwitchLastApp` (`triggerType="SideSlideHold"`, `regionType="all"`).
   - PLT-hooks `Resources_get_identifier*` and `Resources_get_text*` on both `libapp_launcher.so` and `libresources_frb.so` to supply the localized label.
4. **Gesture hijack & task switching**:
   - Inline-hooks `SideSlideHoldAction::read_from_settings` (while observing `settings_global_get_string` via PLT hook) so `QuickSwitchLastApp` emulates `IntentBall` without breaking the Settings checkmark.
   - Inline-hooks `intent_ball_helper::start_voice_service` to suppress XiaoAi, fire `HapticFeedback_perform_ext_haptic_feedback` using a safe heap `Arc<Runtime>` pointer captured from `content_resolver_new`, and schedule switching on a detached worker thread (`25ms` delay to avoid deadlocking `IntentBallHelper`'s mutex).
   - Calls `Task_get_tasks`, `Task_get_recent_tasks`, and `Scene_start_activity_from_recents` to switch to the previous standard task (properly releasing `RVec<Unique<T>>` via its destructor vtable).
5. **Teardrop icon preview & hook persistence**:
   - Inline-hooks `GestureInputBackHelper::on_swipe_start`, `GestureInputBackHelper::on_swipe_process`, `GestureBackArrowView::calculate_positions`, `PathArrowProxy::draw`, and `BitmapArrowProxy::draw` to preload the previous app's icon on a worker thread, expand the teardrop bubble during hold, support pull-back-to-cancel, and render the squircle icon (or colored `⇄` fallback).
   - Resolves package icons via `get_resources` (plus `SafeOwnedAssetManager` + `Resources_with_configuration` fallback for split APKs), parsing binary AXML directly in pure C and rasterizing `<vector>` / `<shape>` drawables offscreen with `RustCanvas_init_raster` + `Path_*` (zero `libm.so` dependency).
   - Locks every inline-hooked page with `mlock()` and performs rate-limited self-healing from immortal `rw-p` GOT PLT hooks if `madvise(MADV_DONTNEED)` ever reverts patched pages.

## Compatibility

### Root Managers

Requires **Zygisk Next v1.5.2+** with `ZN_RUNTIME_HYOS` (API v1) and `ZygiskNextModule` (API v4):

| Root Manager | Status | Notes |
| --- | --- | --- |
| **KernelSU / KernelSU Next** | Supported | With Zygisk Next installed |
| **APatch** | Supported | With Zygisk Next installed |
| **Magisk (v20.4+)** | Supported | **Turn off built-in Zygisk** and install Zygisk Next |
| Magisk built-in Zygisk / other Zygisk forks | Unsupported | Must support `zn_modules.txt` and `ZN_RUNTIME_HYOS` |

LSPosed is **not** required.

### Systems & Devices

| Item | Requirement |
| --- | --- |
| ROM / Runtime | HyperOS 4 with Rust Runtime (`/system_ext/bin/hyos_spawner`) and Rust launcher (`libapp_launcher.so`) |
| Architecture | `arm64-v8a` (linked with `-z max-page-size=16384` for 4KB & 16KB page kernels) |
| Config Anchor | Uses `com.miui.securitycenter` `entity_config.xml` (`SecurityCenterGlobalDock`), with an **experimental (untested)** fallback to `com.miui.home` `entity_config.xml` + `Bundle_get_i32` capability bypass for older XiaoAi / Security Center versions |
| Tested On | `peridot`, Android 17, `OS4.0.5.0.XNPCNXM`, KernelSU + Zygisk Next `1.5.2` |
| Coexistence | Fully compatible with `fix_predictive_back` (no overlapping inline hooks) |
| Unsupported | HyperOS 1 / 2 / 3 (Java/ART launcher), non-HyperOS ROMs, `armeabi-v7a`, `x86_64` |

## Installation

1. Ensure **Zygisk Next v1.5.2+** is installed and active (if on Magisk, disable built-in Zygisk).
2. Download `hyperos-side-slide-prev-app-v*.zip` from [Releases](https://github.com/KonAyame774/hyperos-side-slide-prev-app/releases/latest).
3. Flash the ZIP in KernelSU, APatch, or Magisk app (recovery flashing is not supported).
4. **Reboot** the device (`hyos_spawner` loads `zn_modules.txt` modules during startup).
5. Open **System Navigation → Full screen gestures → Shortcuts → Side-slide and hold** and select **Switch to previous app** (`返回上個應用程式`).
6. *(Optional)* Open the module's **WebUI** in KernelSU / APatch (or tap **Action** in Magisk, or run `settings put global side_slide_prev_app_delay_ms <ms>`) to fine-tune the hold trigger delay (`50~2000 ms`, live immediately without rebooting).

## Verification

Check that Zygisk Next injected the module into `hyos_spawner`:

```sh
/data/adb/modules/zygisksu/bin/znctl dump-zn -sa | grep -A 3 hyperos_side_slide_prev_app
```

Check runtime logs:

```sh
logcat -s SideSlidePrevApp
```

## Building from Source

```sh
# On Termux (with clang, lld, ndk-sysroot, python) or Linux/macOS with ANDROID_NDK_HOME set
python3 build.py
```

Outputs are written to `dist/hyperos-side-slide-prev-app-v*.zip` and `dist/SHA256SUMS.txt`. When built on Termux, `build.py` invokes `ld.lld` directly so the resulting `.so` only depends on `liblog.so`, `libdl.so`, and `libc.so` with zero `DT_RUNPATH`.

## Credits

- [compose-miuix-ui/miuix](https://github.com/compose-miuix-ui/miuix) (Apache-2.0 — MIUIX design tokens, components, and floating bar conventions)
- [Kyant0/AndroidLiquidGlass](https://github.com/Kyant0/AndroidLiquidGlass) (Apache-2.0 — Liquid Glass refraction/dispersion/highlight shaders and damped drag physics adapted to WebGL2)
- [tiann/KernelSU](https://github.com/tiann/KernelSU) (GPL-3.0 — WebUI bridge, edge-to-edge insets, predictive back stack, and floating glass bar parameters)
- [1812z/HyperIsland](https://github.com/1812z/HyperIsland) (GPL-3.0 — capsule proportion and drag-feel reference; no code included)
- [LSPosed/LSPosed](https://github.com/LSPosed/LSPosed) (UI layout inspiration only; no code or binaries included)
- [Dr-TSNG/ZygiskNext](https://github.com/Dr-TSNG/ZygiskNext) (HyOS Runtime API v1 interoperability)

See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) and [LICENSES/Apache-2.0.txt](LICENSES/Apache-2.0.txt) for full copyright notices and license details.

> **Disclaimer**: This is an independent open-source project and is not affiliated with, endorsed by, or sponsored by Xiaomi Inc. (HyperOS / MIUI).

## License

Licensed under the [GNU General Public License v3.0](LICENSE).
