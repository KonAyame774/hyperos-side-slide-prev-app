# Changelog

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
