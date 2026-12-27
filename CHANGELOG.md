# Changelog

## v2.4.0

### English
- **Toggleable Previous-App Icon Preview (v1.0 Classic Arrow Mode)**:
  - Added `Settings.Global.side_slide_prev_app_show_icon` (`1` = show icon preview [default], `0` = hide icon preview), hot-reloaded live alongside the hold delay setting without rebooting or restarting the launcher (zero extra inline hooks).
  - When disabled (`0`), skips background icon preloading, keeps the back-gesture teardrop bubble at stock unexpanded width, and draws the stock HyperOS white back arrow — restoring the clean v1.0 visual behavior while keeping customizable stepless hold delay and hook persistence.
- **WebUI Integration (`webroot/index.html`)**:
  - Added synchronized **Show Previous App Icon** switches in **Tuning → Quick Actions** and **Settings → Module & Interaction** (trilingual, silent toggle, synced with system `Settings.Global` on load/refresh and Reset All), plus matching stock-arrow preview mode in the Hold Feel Simulator.

### 繁體中文
- **新增「顯示上個應用程式圖示」即時開關（關閉後恢復 v1.0 原生箭頭模式）**：
  - 新增 `Settings.Global.side_slide_prev_app_show_icon`（預設 `1` 開啟；設為 `0` 關閉），與停頓延遲設定一同每 250 ms 即時熱更新，**免重啟、下一次側滑立即生效**（不增加任何額外 inline hook）。
  - 關閉後會跳過背景圖示預載、不展開返回氣泡寬度，並直接繪製系統原生白色返回箭頭，呈現與 v1.0 相同的簡潔外觀（同時保留無極延遲調整與 Hook 持久化保護）。
- **WebUI 同步支援（`webroot/index.html`）**：
  - 於 **調整 → 快速操作** 與 **設定 → 模組與互動** 同步加入三語「顯示上個應用程式圖示」開關（靜默切換無彈窗，啟動／重整自動讀取系統狀態，重設全部時恢復開啟），並於手感模擬測試區即時呈現對應外觀。

### 简体中文
- **新增「显示上一个应用图标」实时开关（关闭后恢复 v1.0 原生箭头模式）**：
  - 新增 `Settings.Global.side_slide_prev_app_show_icon`（默认 `1` 开启；设为 `0` 关闭），与停顿延迟设置一同每 250 ms 实时热更新，**免重启、下一次侧滑立即生效**（不增加任何额外 inline hook）。
  - 关闭后会跳过后台图标预载、不展开返回气泡宽度，并直接绘制系统原生白色返回箭头，呈现与 v1.0 相同的简洁外观（同时保留无极延迟调整与 Hook 持久化保护）。
- **WebUI 同步支持（`webroot/index.html`）**：
  - 在 **调整 → 快速操作** 与 **设置 → 模块与交互** 同步加入三语「显示上一个应用图标」开关（静默切换无弹窗，启动／刷新自动读取系统状态，重置全部时恢复开启），并在手感模拟测试区实时呈现对应外观。

## v2.3.0

### English
- **Redesigned MIUIX × WebGL2 Liquid Glass Offline WebUI (`webroot/index.html`)**:
  - Rebuilt non-dock UI to follow official `compose-miuix-ui/miuix` tokens (Dark/Light/System palettes, collapsing `TopAppBar`, `Card`, `Switch`, keypoint `Slider`, `TabRowWithContour`, `OverlayDialog`, and anchored HyperOS-style language dropdown).
  - Added dual-layer **WebGL2 Liquid Glass floating bottom bar** (adapted from `Kyant0/AndroidLiquidGlass` & `KernelSU` visual parameters) featuring real-time convex SDF refraction, 7-band chromatic dispersion, 45° dual-peak specular rims, and damped spring drag-to-select (also supports smooth non-liquid slide-to-select when Liquid Glass is toggled off).
  - Added clean standard **History API native back navigation** (top-level tabs stay at depth 0 so Android/KernelSU native back exits directly; sub-pages `Theme`/`About` and modals push history before DOM mutation and honor `PopStateEvent.hasUAVisualTransition` with zero fake JS edge-swipe interception), direction-aware opaque horizontal page transitions, a **Theme** sub-page, and an **About** sub-page with open-source credits and license info.
  - Displays live full system/runtime versions in KernelSU / APatch WebUI (`Zygisk Next <full version> · <full HyperOS incremental version>`, installed `module.prop` version, and device/Android release) via Root Shell, with silent switches, KernelSU edge-to-edge safe insets, and external browser launching for About links.
- **Open-Source License & Compliance Cleanup**:
  - Replaced `src/zygisk_next_api.h` with a minimal clean-room C ABI header (`src/zn_hyos_abi.h`, verified bit-for-bit identical compiled `.so`).
  - Added `THIRD_PARTY_NOTICES.md` and `LICENSES/Apache-2.0.txt`, added SPDX/GPL-3.0 headers to source files, and bundled license notices directly into the flashable module ZIP.

### 繁體中文
- **全新 MIUIX × WebGL2 液態玻璃離線 WebUI（`webroot/index.html`）**：
  - 全面對齊官方 `compose-miuix-ui/miuix` 設計規範（深色／淺色／跟隨系統色盤、滾動折疊大標題、卡片、開關、刻度滑桿、分段切換列、對話框與 HyperOS 風格錨定語言下拉選單）。
  - 新增雙層 **WebGL2 液態玻璃懸浮底部欄**（移植自 `Kyant0/AndroidLiquidGlass` 並參考 `KernelSU` 外層液態玻璃參數），支援即時 SDF 凸透鏡折射、7 段光譜色散、45° 雙峰鏡面邊緣高光與彈簧阻尼滑動選擇（關閉液態玻璃時亦支援流暢懸浮滑選）。
  - 採用標準 **History API 系統原生返回整合**（主分頁維持深度 0，直接交由 Android／KernelSU 系統原生返回退出；「主題／關於」子頁面與彈窗於 DOM 更新前寫入歷史並相容 `PopStateEvent.hasUAVisualTransition`，零假手勢攔截），搭配不透明頁面橫移轉場、獨立 **主題** 與 **關於** 子頁面。
  - 於 KernelSU / APatch WebUI 透過 Root Shell 即時讀取並顯示完整版本號（例如 `Zygisk Next` 完整版本與 `OS4.x` 完整版號、模組版本與機型／Android 版本），開關切換安靜無彈窗干擾，並支援 WebUI 安全邊距與外部瀏覽器開啟連結。
- **開源授權與合規整理**：
  - 將原本的 `src/zygisk_next_api.h` 替換為最小潔淨室 C ABI 宣告檔 `src/zn_hyos_abi.h`（已驗證編譯出的 `.so` 位元組完全一致）。
  - 補齊 `THIRD_PARTY_NOTICES.md`、`LICENSES/Apache-2.0.txt` 與各原始碼 SPDX / GPL-3.0 授權標頭，並於刷入用 ZIP 內一併附帶完整授權檔案。

### 简体中文
- **全新 MIUIX × WebGL2 液态玻璃离线 WebUI（`webroot/index.html`）**：
  - 全面对齐官方 `compose-miuix-ui/miuix` 设计规范（深色／浅色／跟随系统色盘、滚动折叠大标题、卡片、开关、刻度滑杆、分段切换栏、对话框与 HyperOS 风格锚定语言下拉菜单）。
  - 新增双层 **WebGL2 液态玻璃悬浮底部栏**（移植自 `Kyant0/AndroidLiquidGlass` 并参考 `KernelSU` 外层液态玻璃参数），支持实时 SDF 凸透镜折射、7 段光谱色散、45° 双峰镜面边缘高光与弹簧阻尼滑动选择（关闭液态玻璃时同样支持流畅悬浮滑选）。
  - 采用标准 **History API 系统原生返回整合**（主分页维持深度 0，直接交由 Android／KernelSU 系统原生返回退出；「主题／关于」子页面与弹窗在 DOM 更新前写入历史并兼容 `PopStateEvent.hasUAVisualTransition`，零假手势拦截），搭配不透明页面横移转场、独立 **主题** 与 **关于** 子页面。
  - 在 KernelSU / APatch WebUI 中通过 Root Shell 实时读取并显示完整版本号（例如 `Zygisk Next` 完整版本与 `OS4.x` 完整版号、模块版本与机型／Android 版本），开关切换静默无弹窗干扰，并支持 WebUI 安全边距与外部浏览器打开链接。
- **开源许可与合规整理**：
  - 将原本的 `src/zygisk_next_api.h` 替换为最小洁净室 C ABI 声明文件 `src/zn_hyos_abi.h`（已验证编译出的 `.so` 字节完全一致）。
  - 补齐 `THIRD_PARTY_NOTICES.md`、`LICENSES/Apache-2.0.txt` 与各源码 SPDX / GPL-3.0 许可标头，并在刷入用 ZIP 中一并附带完整许可文件。

## v2.2

### English
- **Customizable Side-Slide Hold Trigger Delay (Stepless `50~2000 ms`, default `250 ms`)**:
  - Dynamically calibrates `IntentBallPauseDetector`'s pause duration (`+0x38`, stock `50 ms`) and fallback duration (`+0x40`, stock `450 ms`) inside `IntentBallPauseDetector::reset` (zero extra inline hooks or `mlock` pages, update-safe offset probing) so slow Back swipes no longer trigger accidental app switches.
  - Only applies when `QuickSwitchLastApp` is active — native XiaoAi (`50/450 ms`) and Sidebar (`50/600 ms`) timings remain completely untouched.
  - Reads `Settings.Global.side_slide_prev_app_delay_ms` live (rate-limited polling, persists across reboots) so delay changes take effect immediately on the next swipe without rebooting or restarting the launcher.
- **MIUIX-Styled Offline WebUI (`webroot/index.html`)**:
  - Built-in WebUI for KernelSU / KernelSU Next / APatch / KSUWebUI / MMRL with automatic Light/Dark mode and trilingual UI (繁體中文 / 简体中文 / English).
  - Features a 1 ms stepless MIUIX capsule slider (`50~2000 ms`), direct numeric input, 5 quick presets (`50 / 150 / 250 / 500 / 1000 ms`), one-tap enable button, and an interactive press-and-hold timing tester with progress & vibration feedback.
- **Magisk `action.sh` Support**:
  - Magisk users without a WebUI app can tap the module's Action button to cycle presets (`250 → 500 → 750 → 1000 → 50 → 150 ms`), or set any value via `settings put global side_slide_prev_app_delay_ms <ms>`.

### 繁體中文
- **自訂側滑停頓觸發時間（`50~2000 ms` 1 ms 無極調整，預設 `250 ms`）**：
  - 於既有的 `IntentBallPauseDetector::reset` 掛鉤中動態校準原生停頓門檻（`+0x38`，原生僅 `50 ms`）與保底時間（`+0x40`，原生 `450 ms`），不增加任何 inline hook 與 `mlock` 頁數且具備防偏移探測，解決一般返回滑慢一點就誤觸切換的問題。
  - 僅在選擇「返回上個應用程式」時生效，完全不影響原生超級小愛與側邊工具箱的停頓手感。
  - 即時節流讀取 `Settings.Global.side_slide_prev_app_delay_ms`（重啟後自動保留），調整後**免重啟、下一次側滑立即生效**。
- **MIUIX 風格離線 WebUI（`webroot/index.html`）**：
  - 支援 KernelSU / KernelSU Next / APatch / KSUWebUI / MMRL，零外部依賴、自動跟隨淺色／深色主題，內建繁中／簡中／英文切換。
  - 提供 1 ms 無極膠囊滑桿（`50~2000 ms`）、點擊數字直接輸入、5 組快速預設（`50 / 150 / 250 / 500 / 1000 ms`）、一鍵啟用與按住即時手感測試區（進度條＋震動回饋）。
- **新增 Magisk `action.sh`**：
  - 未安裝 WebUI 的 Magisk 用戶可直接點模組 Action 鈕循環切換預設時間（`250 → 500 → 750 → 1000 → 50 → 150 ms`），或手動執行 `settings put global side_slide_prev_app_delay_ms <ms>`。

### 简体中文
- **自定义侧滑停顿触发时间（`50~2000 ms` 1 ms 无极调整，默认 `250 ms`）**：
  - 在既有的 `IntentBallPauseDetector::reset` 挂钩中动态校准原生停顿门槛（`+0x38`，原生仅 `50 ms`）与保底时间（`+0x40`，原生 `450 ms`），不增加额外 inline hook 与 `mlock` 页数且具备防偏移探测，解决普通返回滑慢一点就误触切换的问题。
  - 仅在选择“返回上一个应用”时生效，完全不影响原生超级小爱与侧边工具箱的停顿手感。
  - 实时节流读取 `Settings.Global.side_slide_prev_app_delay_ms`（重启后自动保留），调整后**免重启、下一次侧滑立即生效**。
- **MIUIX 风格离线 WebUI（`webroot/index.html`）**：
  - 支持 KernelSU / KernelSU Next / APatch / KSUWebUI / MMRL，零外部依赖、自动跟随浅色／深色主题，内置繁中／简中／英文切换。
  - 提供 1 ms 无极胶囊滑杆（`50~2000 ms`）、点击数字直接输入、5 组快速预设（`50 / 150 / 250 / 500 / 1000 ms`）、一键启用与按住实时手感测试区（进度条＋震动反馈）。
- **新增 Magisk `action.sh`**：
  - 未安装 WebUI 的 Magisk 用户可直接点击模块 Action 按钮循环切换预设时间（`250 → 500 → 750 → 1000 → 50 → 150 ms`），或手动执行 `settings put global side_slide_prev_app_delay_ms <ms>`。

## v2.1

### English
- **[Experimental / Untested]** Added capability-gate bypass for HyperOS 4 Rust launcher devices whose **XiaoAi (`com.miui.voiceassist`)** or **Security Center (`com.miui.securitycenter`)** versions lack the native `<meta-data>` flags (`ShortcutKeyWakeUpVersion >= 5` / `support_slide_side_hold == 1`) and therefore hide the **Side-slide and hold** settings entry.
  - PLT-hooks `Bundle_get_i32` and `Bundle_contains_key` in `libapp_launcher.so` so both the Flutter settings page and Rust `side_slide_hold_capability` unlock the **Side-slide and hold** menu.
  - Adds automatic fallback AXML injection via `com.miui.home`'s own `res/xml/entity_config.xml` when older `com.miui.securitycenter` APKs do not contain `entity_config.xml`.
  - Adds a safety guard in `SideSlideHoldAction::read_from_settings` that clamps stale `SecurityCenterGlobalDock` / `VoiceAssistantIntentBall` defaults to `None` whenever the corresponding app was bypassed, preventing unintended invocation of unsupported native features.
  - **Note**: This bypass & fallback path has only been verified statically and via unit tests — it has **not** yet been live-tested on a device with older XiaoAi / Security Center. Updating XiaoAi (`8.2.65+`) and Security Center (`13.6.5+`) remains the most reliable option if you encounter issues.

### 繁體中文
- **【實驗性功能／未經實機測試】** 新增 `SideSlideHoldCapability` 門檻繞過與回退注入機制，針對已搭載澎湃 OS 4 Rust 桌面、但因 **超級小愛（`com.miui.voiceassist`）** 或 **手機管家（`com.miui.securitycenter`）** 版本較舊而缺少 `<meta-data>` 旗標（`ShortcutKeyWakeUpVersion >= 5` / `support_slide_side_hold == 1`）導致設定頁隱藏「側滑停頓叫出功能」的機型：
  - 於 `libapp_launcher.so` PLT 掛鉤 `Bundle_get_i32` 與 `Bundle_contains_key`，同步解鎖 Flutter 設定頁與 Rust 端的 `side_slide_hold_capability` 檢查。
  - 若舊版手機管家缺少 `entity_config.xml`，自動改由 `com.miui.home` 內建的 `res/xml/entity_config.xml` 執行 `QuickSwitchLastApp` 回退注入。
  - 於 `SideSlideHoldAction::read_from_settings` 加入安全防呆：若某個系統 App 是經由繞過解鎖的舊版，在未改選「返回上個應用程式」前會將殘留預設值壓為 `None`，避免誤觸發舊版 App 不支援的原生功能。
  - **注意**：此繞過與回退機制目前僅完成靜態分析與單元測試，**尚未於舊版超級小愛／手機管家環境進行實機驗證**；若遇到異常，建議直接將超級小愛更新至 `8.2.65+`、手機管家更新至 `13.6.5+`。

### 简体中文
- **【实验性功能／未经实机测试】** 新增 `SideSlideHoldCapability` 门槛绕过与回退注入机制，针对已搭载澎湃 OS 4 Rust 桌面、但因 **超级小爱（`com.miui.voiceassist`）** 或 **手机管家（`com.miui.securitycenter`）** 版本较旧而缺少 `<meta-data>` 标志（`ShortcutKeyWakeUpVersion >= 5` / `support_slide_side_hold == 1`）导致设置页隐藏“侧滑停顿呼出功能”的机型：
  - 在 `libapp_launcher.so` PLT 挂钩 `Bundle_get_i32` 与 `Bundle_contains_key`，同步解锁 Flutter 设置页与 Rust 端的 `side_slide_hold_capability` 检查。
  - 若旧版手机管家缺少 `entity_config.xml`，自动改由 `com.miui.home` 内置的 `res/xml/entity_config.xml` 执行 `QuickSwitchLastApp` 回退注入。
  - 在 `SideSlideHoldAction::read_from_settings` 加入安全防呆：若对应系统 App 是经由绕过解锁的旧版，在未改选“返回上一个应用”前会将残留默认值压为 `None`，避免误触发旧版 App 不支持的原生功能。
  - **注意**：此绕过与回退机制目前仅完成静态分析与单元测试，**尚未在旧版超级小爱／手机管家环境下进行实机验证**；若遇到异常，建议直接将超级小爱更新至 `8.2.65+`、手机管家更新至 `13.6.5+`。

## v2.0

### English
- Added MIUI 10-style rounded squircle preview of the previous app's icon inside the expanded black back-gesture teardrop bubble during edge-swipe-and-hold, with smooth crossfade/pop-in animation, an 8-entry LRU bitmap cache, and pull-back-to-cancel gesture.
- Added full icon loading pipeline supporting MIUI themed icons (`miui_mod_icons`), `TaskDescription` in-memory icons, raster PNG/WebP/JPEG, `<adaptive-icon>`, nested `<inset>` / `<scale>` / `<bitmap>` / `<shape>` / `<layer-list>` / `<selector>` / `<color>`, pure-C binary AXML parsing and offscreen `<vector>` / `<shape>` rasterization via `RustCanvas_init_raster` + `Path_*` (zero `libm.so` dependency), and split-APK fallback via `SafeOwnedAssetManager` + `Resources_with_configuration` (plus `roundIconRes` and color-state-list fallbacks).
- Added inline hook persistence using `mlock()` plus rate-limited self-healing triggered from immortal `rw-p` GOT PLT hooks so Xiaomi UMMS `madvise(MADV_DONTNEED)` cannot wipe the injected option or gesture hooks.
- Fixed `XmlBlock -> XmlBlock_get_xml_parser -> AXMLParser` handling and the `AXMLParser_get_attribute_resource_value` signature.

### 繁體中文
- 新增 MIUI 10 風格的上個應用圓角矩形（squircle）圖示預覽，側滑停頓時於展開的黑色返回手勢氣泡內顯示，搭配平滑淡入/彈出動畫、8 筆 LRU 點陣圖快取與回拉取消（pull-back-to-cancel）手勢。
- 新增完整圖示載入管線：支援 MIUI 主題圖示（`miui_mod_icons`）、`TaskDescription` 記憶體圖示、點陣 PNG/WebP/JPEG、`<adaptive-icon>`、巢狀 `<inset>` / `<scale>` / `<bitmap>` / `<shape>` / `<layer-list>` / `<selector>` / `<color>`、純 C 二進位 AXML 解析與透過 `RustCanvas_init_raster` + `Path_*` 離屏渲染 `<vector>` / `<shape>`（零 `libm.so` 依賴），以及 split APK 回退（`SafeOwnedAssetManager` + `Resources_with_configuration`、`roundIconRes` 與 `ColorStateList` 回退）。
- 新增 inline hook 持久化保護：以 `mlock()` 鎖定補丁程式碼頁，並由常駐 `rw-p` GOT PLT hook 進行限速自癒，防止小米 UMMS `madvise(MADV_DONTNEED)` 抹除已注入的選項與手勢掛鉤。
- 修正 `XmlBlock -> XmlBlock_get_xml_parser -> AXMLParser` 流程與 `AXMLParser_get_attribute_resource_value` 函式簽名。

### 简体中文
- 新增 MIUI 10 风格的上个应用圆角矩形（squircle）图标预览，侧滑停顿时在展开的黑色返回手势气泡内显示，配合平滑淡入/弹出动画、8 项 LRU 位图缓存与回拉取消（pull-back-to-cancel）手势。
- 新增完整图标加载管线：支持 MIUI 主题图标（`miui_mod_icons`）、`TaskDescription` 内存图标、位图 PNG/WebP/JPEG、`<adaptive-icon>`、嵌套 `<inset>` / `<scale>` / `<bitmap>` / `<shape>` / `<layer-list>` / `<selector>` / `<color>`、纯 C 二进制 AXML 解析与通过 `RustCanvas_init_raster` + `Path_*` 离屏渲染 `<vector>` / `<shape>`（零 `libm.so` 依赖），以及 split APK 回退（`SafeOwnedAssetManager` + `Resources_with_configuration`、`roundIconRes` 与 `ColorStateList` 回退）。
- 新增 inline hook 持久化保护：以 `mlock()` 锁定补丁代码页，并由常驻 `rw-p` GOT PLT hook 进行限速自愈，防止小米 UMMS `madvise(MADV_DONTNEED)` 抹除已注入的选项与手势挂钩。
- 修复 `XmlBlock -> XmlBlock_get_xml_parser -> AXMLParser` 流程与 `AXMLParser_get_attribute_resource_value` 函数签名。

## v1.0

### English
- Initial public release packaged as a flashable KernelSU / APatch / Magisk module (requires **Zygisk Next v1.5.2+** with HyOS Runtime API v1).
- Injects a new `QuickSwitchLastApp` option into **System Navigation → Full screen gestures → Shortcuts → Side-slide and hold** (`Settings.Global.SideSlideHold`) with localized labels (`返回上個應用程式` / `返回上一个应用` / `Switch to previous app`) by hooking `nav_app_config_load_helper::load_app_config`, `AXMLParser_*`, and `Resources_get_identifier*` / `Resources_get_text*` across `libapp_launcher.so` and `libresources_frb.so`.
- Intercepts `SideSlideHoldAction::read_from_settings` and `intent_ball_helper::start_voice_service` to hijack the `IntentBall` hold gesture path without waking XiaoAi, triggers crisp haptic feedback on hold detection (safely cloning the heap `Arc<Runtime>` pointer), blocks the Back gesture, and switches asynchronously to the previous standard app task on `ACTION_UP` (skipping PiP / Freeform windows) using `Task_get_tasks`, `Task_get_recent_tasks`, and `Scene_start_activity_from_recents`.
- Resolves internal Rust symbols dynamically from `.gnu_debugdata` (including APK-embedded `libapp_launcher.so` via `/system/lib64/liblzma.so` 7-Zip `XzUnpacker_*`), with zero hardcoded offsets or crate hashes.
- Includes `build.py` (supports Termux native `clang` + `ld.lld` with zero `DT_RUNPATH` and `ANDROID_NDK_HOME`), `update.json`, 16KB page-size alignment (`-z max-page-size=16384`), and trilingual READMEs (English / 繁體中文 / 简体中文).

### 繁體中文
- 首次公開發布，打包為可直接刷入的 KernelSU / APatch / Magisk 模組（需搭配支援 HyOS Runtime API v1 的 **Zygisk Next v1.5.2+**）。
- 掛鉤 `libapp_launcher.so` 的 `nav_app_config_load_helper::load_app_config` 與 `AXMLParser_*`，並同時在 `libapp_launcher.so` 與 `libresources_frb.so` 掛鉤 `Resources_get_identifier*` / `Resources_get_text*`，於 **系統導航方式 → 全螢幕手勢 → 快捷功能 → 側滑停頓叫出功能**（`Settings.Global.SideSlideHold`）加入 `QuickSwitchLastApp` 選項（繁中：`返回上個應用程式`、簡中：`返回上一个应用`、其他：`Switch to previous app`）。
- 攔截 `SideSlideHoldAction::read_from_settings` 與 `intent_ball_helper::start_voice_service`，複用 `IntentBall`（靈感球）手勢路徑而不喚醒超級小愛；停頓觸發時安全複製堆上的 `Arc<Runtime>` 指標執行震動回饋並阻擋返回手勢，放開手指（`ACTION_UP`）後於背景執行緒透過 `Task_get_tasks`、`Task_get_recent_tasks`（單次釋放 `RVec<Unique<T>>`）與 `Scene_start_activity_from_recents` 切換回上一個標準應用程式（略過 PiP / Freeform 視窗）。
- 支援透過 `/system/lib64/liblzma.so`（7-Zip `XzUnpacker_*`）直接解壓 `base.apk` 內嵌 `libapp_launcher.so` 的 `.gnu_debugdata` 動態解析符號，不寫死偏移位址或 crate hash。
- 內附 `build.py`（支援 Termux 原生零 `DT_RUNPATH` 建置與 `ANDROID_NDK_HOME`）、`update.json`、16KB 頁對齊（`-z max-page-size=16384`）以及三語說明文件。

### 简体中文
- 首次公开发布，打包为可直接刷入的 KernelSU / APatch / Magisk 模块（需搭配支持 HyOS Runtime API v1 的 **Zygisk Next v1.5.2+**）。
- 挂钩 `libapp_launcher.so` 的 `nav_app_config_load_helper::load_app_config` 与 `AXMLParser_*`，并同时在 `libapp_launcher.so` 与 `libresources_frb.so` 挂钩 `Resources_get_identifier*` / `Resources_get_text*`，在 **系统导航方式 → 全面屏手势 → 快捷功能 → 侧滑停顿呼出功能**（`Settings.Global.SideSlideHold`）中添加 `QuickSwitchLastApp` 选项（繁中：`返回上個應用程式`、简中：`返回上一个应用`、其他：`Switch to previous app`）。
- 拦截 `SideSlideHoldAction::read_from_settings` 与 `intent_ball_helper::start_voice_service`，复用 `IntentBall`（灵感球）手势路径而不唤醒超级小爱；停顿触发时安全复制堆上的 `Arc<Runtime>` 指针执行震动反馈并阻断返回手势，松手（`ACTION_UP`）后在后台线程通过 `Task_get_tasks`、`Task_get_recent_tasks`（单次释放 `RVec<Unique<T>>`）与 `Scene_start_activity_from_recents` 切换回上一个标准应用（跳过 PiP / Freeform 窗口）。
- 支持通过 `/system/lib64/liblzma.so`（7-Zip `XzUnpacker_*`）直接解压 `base.apk` 内嵌 `libapp_launcher.so` 的 `.gnu_debugdata` 动态解析符号，不硬编码偏移地址或 crate hash。
- 内置 `build.py`（支持 Termux 原生零 `DT_RUNPATH` 构建与 `ANDROID_NDK_HOME`）、`update.json`、16KB 页对齐（`-z max-page-size=16384`）以及三语说明文档。
