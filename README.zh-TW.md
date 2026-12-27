[English](README.md) | **繁體中文** | [简体中文](README.zh-CN.md)

# HyperOS 側滑停頓返回上個應用程式

[![Latest Release](https://img.shields.io/github/v/release/KonAyame774/hyperos-side-slide-prev-app)](https://github.com/KonAyame774/hyperos-side-slide-prev-app/releases/latest) [![License: GPL v3](https://img.shields.io/badge/License-GPLv3-blue.svg)](LICENSE)

專為 **HyperOS 4 Rust/Flutter 桌面（`com.miui.home`）** 打造的 **Zygisk Next HyOS Runtime** 模組，可在 **側滑停頓叫出功能** 選單中加入 **「返回上個應用程式」** 選項，側滑停頓並放開手指後即可切換回上一個應用程式。

<p align="center">
  <img src="assets/demo-mockup.gif" width="420" alt="側滑停頓返回上個應用程式示意動畫" />
</p>

## 功能特色

- 直接在 **系統導航方式 → 全螢幕手勢 → 快捷功能 → 側滑停頓叫出功能**（`Settings.Global.SideSlideHold`）加入 `QuickSwitchLastApp` 選項。
- 依系統語系自動顯示名稱：
  - 繁體中文（`zh-Hant` / `TW` / `HK` / `MO`）：`返回上個應用程式`
  - 簡體中文（`zh`）：`返回上一个应用`
  - 其他語系：`Switch to previous app`
- 複用原生 `IntentBall`（超級小愛靈感球）手勢路徑，**不會喚醒超級小愛**。
- 停頓觸發時給予震動回饋，並阻擋原本的返回手勢。
- 放開手指（`ACTION_UP`）後切換回上一個標準應用程式（略過 PiP / Freeform 視窗）。
- 若手勢取消（`ACTION_CANCEL`）或往螢幕邊緣回拉（pull-back-to-cancel），不會誤切換應用程式。
- **自訂無極停頓觸發時間（`50~2000 ms`，預設 `250 ms`）**：改善原生靈感球路徑僅 `50 ms` 容易誤觸的問題，透過 `Settings.Global.side_slide_prev_app_delay_ms` 免重啟即時生效，且不影響原生超級小愛與側邊工具箱。
  - 內建 **MIUIX × WebGL2 液態玻璃離線 WebUI**（支援 KernelSU / KernelSU Next / APatch / KSUWebUI / MMRL），提供 1 ms 無極膠囊滑桿、點擊數字直接輸入、快速預設、按住手感測試區、系統完整版本即時讀取、主題／關於子頁面與系統原生返回整合；Magisk 用戶另附 **`action.sh`** 一鍵循環切換預設。
- 停頓時於展開的黑色返回手勢氣泡內顯示 MIUI 10 風格的上個應用圓角矩形（squircle）圖示預覽，搭配平滑淡入/彈出動畫與 8 筆 LRU 點陣圖快取（可透過 WebUI 或 `Settings.Global.side_slide_prev_app_show_icon` `0`/`1` 免重啟即時開關，關閉後恢復 v1.0 原生返回箭頭樣式）。
  - 完整圖示載入管線：支援 MIUI 主題圖示（`miui_mod_icons`）、`TaskDescription` 記憶體圖示、點陣 PNG/WebP/JPEG、`<adaptive-icon>`、巢狀 `<inset>`/`<scale>`/`<bitmap>`/`<shape>`/`<layer-list>`/`<selector>`/`<color>`、純 `<vector>` 向量 XML（透過 `RustCanvas_init_raster` + `Path_*` 離屏繪製）以及 split APK（`SafeOwnedAssetManager` + `Resources_with_configuration`）。
- **【實驗性功能／未經實機測試】** 針對超級小愛（`com.miui.voiceassist`）或手機管家（`com.miui.securitycenter`）版本較舊而隱藏「側滑停頓叫出功能」的澎湃 OS 4 Rust 桌面機型，嘗試透過繞過 `ShortcutKeyWakeUpVersion` / `support_slide_side_hold` 門檻並回退至 `com.miui.home` 的 `entity_config.xml` 來強制解鎖選項（尚未於舊版系統 App 環境實機測試）。
- 透過 `mlock()` 鎖定 inline hook 頁面，並搭配由 GOT PLT hook 觸發的限速自癒機制，防止小米 UMMS `madvise(MADV_DONTNEED)` 抹除已注入的選項與手勢掛鉤。

## 運作原理

由於 HyperOS 4 的 `com.miui.home` 由 `/system_ext/bin/hyos_spawner` 啟動（獨立於 ART/JNI），傳統 `zygisk/` 模組不會注入。本模組採用 Zygisk Next 的原生 **HyOS Runtime API**（`zn_modules.txt` + `ZygiskNextHyosModule`）：

1. **精準注入**：透過 `zn_modules.txt` 僅注入 `/system_ext/bin/hyos_spawner`，並於 `onAppSpecialized` 篩選 `process_name == "com.miui.home"`。
2. **更新安全的符號解析**：
   - 在 `hyos_spawner`、`libhyper_os_flutter.so` 與 `libhyper_os_sys.dylib.so` PLT 掛鉤 `dlopen` / `android_dlopen_ext`。
   - 透過 `.gnu_debugdata` 動態比對內部 Rust 函式（`load_app_config`、`read_from_settings`、`start_voice_service`、`IntentBallPauseDetector::reset`、`on_swipe_start`、`on_swipe_process`、`calculate_positions`、`PathArrowProxy::draw`、`BitmapArrowProxy::draw`、`get_resources`），支援直接以系統 `/system/lib64/liblzma.so`（7-Zip `XzUnpacker_*`）解壓 `base.apk` 內嵌 `libapp_launcher.so`，不寫死偏移位址或 crate hash。
3. **設定選單注入**：
   - 在 `nav_app_config_load_helper::load_app_config` 查詢 `com.miui.securitycenter`（`SecurityCenterGlobalDock`）時，將目標列表擴充加入 `|QuickSwitchLastApp`。
   - 在 `libapp_launcher.so` PLT 掛鉤 `AXMLParser_*` 動態插入合成 `<entity>` 節點（`triggerType="SideSlideHold"`、`regionType="all"`）。
   - 在 `libapp_launcher.so` 與 `libresources_frb.so` PLT 掛鉤 `Resources_get_identifier*` / `Resources_get_text*` 提供多語系標題。
4. **手勢攔截與切換**：
   - 掛鉤 `SideSlideHoldAction::read_from_settings`（搭配 `settings_global_get_string` PLT 觀察），使 `QuickSwitchLastApp` 模擬 `IntentBall` 行為且不影響設定頁勾選狀態。
   - 掛鉤 `intent_ball_helper::start_voice_service` 阻擋小愛啟動，透過自 `content_resolver_new` 安全保存的堆上 `Arc<Runtime>` 指標觸發 `HapticFeedback_perform_ext_haptic_feedback` 震動回饋，並於獨立背景執行緒延遲 `25ms` 後呼叫 `Task_get_tasks`、`Task_get_recent_tasks` 與 `Scene_start_activity_from_recents` 完成切換（避免 `IntentBallHelper` mutex 死鎖，且正確由 vtable 單次釋放 `RVec<Unique<T>>`）。
5. **返回氣泡圖示預覽與 Hook 持久化**：
   - Inline 掛鉤 `GestureInputBackHelper::on_swipe_start`、`on_swipe_process`、`GestureBackArrowView::calculate_positions`、`PathArrowProxy::draw` 與 `BitmapArrowProxy::draw`，於背景執行緒預載上個應用圖示、停頓時展開氣泡、支援回拉取消，並繪製 squircle 圖示（或帶背景色 `⇄` 回退圖示）。
   - 透過 `get_resources` 讀取應用資源（split APK 自動以 `SafeOwnedAssetManager` + `Resources_with_configuration` 回退重試），以純 C 直接解析二進位 AXML 並呼叫 `RustCanvas_init_raster` + `Path_*` 離屏渲染 `<vector>` / `<shape>`（零 `libm.so` 依賴）。
   - 以 `mlock()` 鎖住所有 inline hook 所在的程式碼頁，並從常駐的 `rw-p` GOT PLT hook 進行限速檢查與自動修復，防止 `madvise(MADV_DONTNEED)` 還原補丁。

## 相容性

### Root 管理器

需安裝 **Zygisk Next v1.5.2+**（支援 `ZN_RUNTIME_HYOS` API v1 與 `ZygiskNextModule` API v4）：

| Root 管理器 | 狀態 | 備註 |
| --- | --- | --- |
| **KernelSU / KernelSU Next** | 支援 | 需搭配 Zygisk Next |
| **APatch** | 支援 | 需搭配 Zygisk Next |
| **Magisk（v20.4+）** | 支援 | **需關閉內建 Zygisk** 並改裝 Zygisk Next |
| Magisk 內建 Zygisk / 其他分支 | 不支援 | 需支援 `zn_modules.txt` 與 `ZN_RUNTIME_HYOS` |

**不需要** LSPosed。

### 系統與裝置

| 項目 | 需求 |
| --- | --- |
| 系統版本 | 僅限 HyperOS 4 且含 Rust Runtime（`/system_ext/bin/hyos_spawner`）與 Rust 桌面（`libapp_launcher.so`） |
| 架構 | `arm64-v8a`（已設定 `-z max-page-size=16384`，相容 4KB 與 16KB 頁大小核心） |
| 設定掛載點 | 優先使用 `com.miui.securitycenter` 的 `entity_config.xml`（`SecurityCenterGlobalDock`），並內建**實驗性（未經實機測試）**的 `Bundle_get_i32` 門檻繞過與 `com.miui.home` `entity_config.xml` 回退注入 |
| 實測環境 | `peridot`、Android 17、`OS4.0.5.0.XNPCNXM`、KernelSU + Zygisk Next `1.5.2` |
| 共存性 | 與 `fix_predictive_back` 完全相容（無重疊的 inline hook） |
| 不適用 | HyperOS 1 / 2 / 3（Java 桌面）、其他品牌 ROM、`armeabi-v7a`、`x86_64` |

## 安裝方式

1. 確認已安裝並啟用 **Zygisk Next v1.5.2+**（Magisk 用戶請關閉內建 Zygisk）。
2. 前往 [Releases](https://github.com/KonAyame774/hyperos-side-slide-prev-app/releases/latest) 下載 `hyperos-side-slide-prev-app-v*.zip`。
3. 在 KernelSU、APatch 或 Magisk App 中刷入（不支援 Recovery 刷入）。
4. **重新啟動手機**（`hyos_spawner` 會在開機時載入 `zn_modules.txt` 模組）。
5. 前往 **系統導航方式 → 全螢幕手勢 → 快捷功能 → 側滑停頓叫出功能**，選擇 **返回上個應用程式**。
6. *（選用）* 在 KernelSU / APatch 開啟本模組的 **WebUI**（或於 Magisk 點擊 **Action**，或執行 `settings put global side_slide_prev_app_delay_ms <ms>`）即可無極微調停頓時間（`50~2000 ms`，免重啟立即生效）。

## 驗證指令

確認 Zygisk Next 已注入模組至 `hyos_spawner`：

```sh
/data/adb/modules/zygisksu/bin/znctl dump-zn -sa | grep -A 3 hyperos_side_slide_prev_app
```

查看執行日誌：

```sh
logcat -s SideSlidePrevApp
```

## 從原始碼建置

```sh
# 可於 Termux（需 clang、lld、ndk-sysroot、python）或設定 ANDROID_NDK_HOME 的 Linux/macOS 環境建置
python3 build.py
```

建置產物位於 `dist/hyperos-side-slide-prev-app-v*.zip` 與 `dist/SHA256SUMS.txt`。於 Termux 建置時會直接呼叫 `ld.lld`，確保 `.so` 僅依賴 `liblog.so`、`libdl.so`、`libc.so` 且無 `DT_RUNPATH`。

## 致謝

- [compose-miuix-ui/miuix](https://github.com/compose-miuix-ui/miuix)（Apache-2.0 — MIUIX 設計規範、元件與懸浮底欄視覺準則）
- [Kyant0/AndroidLiquidGlass](https://github.com/Kyant0/AndroidLiquidGlass)（Apache-2.0 — 液態玻璃折射／色散／高光 Shader 與彈簧阻尼物理，已移植為 WebGL2）
- [tiann/KernelSU](https://github.com/tiann/KernelSU)（GPL-3.0 — WebUI Shell 橋接、安全邊距、預測性返回堆疊與外層液態玻璃參數）
- [1812z/HyperIsland](https://github.com/1812z/HyperIsland)（GPL-3.0 — 懸浮膠囊比例與拖曳形變手感參考，未包含原始碼）
- [LSPosed/LSPosed](https://github.com/LSPosed/LSPosed)（僅介面排版靈感參考，未包含原始碼或二進位檔）
- [Dr-TSNG/ZygiskNext](https://github.com/Dr-TSNG/ZygiskNext)（HyOS Runtime API v1 執行期相容）

完整版權聲明與第三方授權資訊請參閱 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) 與 [LICENSES/Apache-2.0.txt](LICENSES/Apache-2.0.txt)。

> **免責聲明**：本專案為獨立開發的開源專案，與小米科技（Xiaomi / HyperOS / MIUI）無任何關聯或贊助關係。

## 授權條款

以 [GNU General Public License v3.0](LICENSE) 授權。
