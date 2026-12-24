[English](README.md) | **繁體中文** | [简体中文](README.zh-CN.md)

# HyperOS 側滑停頓返回上個應用程式

[![Latest Release](https://img.shields.io/github/v/release/KonAyame774/hyperos-side-slide-prev-app)](https://github.com/KonAyame774/hyperos-side-slide-prev-app/releases/latest) [![License: GPL v3](https://img.shields.io/badge/License-GPLv3-blue.svg)](LICENSE)

專為 **HyperOS 4 Rust/Flutter 桌面（`com.miui.home`）** 打造的 **Zygisk Next HyOS Runtime** 模組，可在 **側滑停頓叫出功能** 選單中加入 **「返回上個應用程式」** 選項，側滑停頓並放開手指後即可切換回上一個應用程式。

## 功能特色

- 直接在 **系統導航方式 → 全螢幕手勢 → 快捷功能 → 側滑停頓叫出功能**（`Settings.Global.SideSlideHold`）加入 `QuickSwitchLastApp` 選項。
- 依系統語系自動顯示名稱：
  - 繁體中文（`zh-Hant` / `TW` / `HK` / `MO`）：`返回上個應用程式`
  - 簡體中文（`zh`）：`返回上一个应用`
  - 其他語系：`Switch to previous app`
- 複用原生 `IntentBall`（超級小愛靈感球）手勢路徑，**不會喚醒超級小愛**。
- 停頓觸發時給予震動回饋，並阻擋原本的返回手勢。
- 放開手指（`ACTION_UP`）後切換回上一個標準應用程式（略過 PiP / Freeform 視窗）。
- 若手勢取消（`ACTION_CANCEL`），不會誤切換應用程式。

## 運作原理

由於 HyperOS 4 的 `com.miui.home` 由 `/system_ext/bin/hyos_spawner` 啟動（獨立於 ART/JNI），傳統 `zygisk/` 模組不會注入。本模組採用 Zygisk Next 的原生 **HyOS Runtime API**（`zn_modules.txt` + `ZygiskNextHyosModule`）：

1. **精準注入**：透過 `zn_modules.txt` 僅注入 `/system_ext/bin/hyos_spawner`，並於 `onAppSpecialized` 篩選 `process_name == "com.miui.home"`。
2. **更新安全的符號解析**：
   - 在 `hyos_spawner`、`libhyper_os_flutter.so` 與 `libhyper_os_sys.dylib.so` PLT 掛鉤 `dlopen` / `android_dlopen_ext`。
   - 透過 `.gnu_debugdata` 動態比對內部 Rust 函式（`load_app_config`、`read_from_settings`、`start_voice_service`、`IntentBallPauseDetector::reset`），支援直接以系統 `/system/lib64/liblzma.so`（7-Zip `XzUnpacker_*`）解壓 `base.apk` 內嵌 `libapp_launcher.so`，不寫死偏移位址或 crate hash。
3. **設定選單注入**：
   - 在 `nav_app_config_load_helper::load_app_config` 查詢 `com.miui.securitycenter`（`SecurityCenterGlobalDock`）時，將目標列表擴充加入 `|QuickSwitchLastApp`。
   - 在 `libapp_launcher.so` PLT 掛鉤 `AXMLParser_*` 動態插入合成 `<entity>` 節點（`triggerType="SideSlideHold"`、`regionType="all"`）。
   - 在 `libapp_launcher.so` 與 `libresources_frb.so` PLT 掛鉤 `Resources_get_identifier*` / `Resources_get_text*` 提供多語系標題。
4. **手勢攔截與切換**：
   - 掛鉤 `SideSlideHoldAction::read_from_settings`（搭配 `settings_global_get_string` PLT 觀察），使 `QuickSwitchLastApp` 模擬 `IntentBall` 行為且不影響設定頁勾選狀態。
   - 掛鉤 `intent_ball_helper::start_voice_service` 阻擋小愛啟動，透過自 `content_resolver_new` 安全保存的堆上 `Arc<Runtime>` 指標觸發 `HapticFeedback_perform_ext_haptic_feedback` 震動回饋，並於獨立背景執行緒延遲 `25ms` 後呼叫 `Task_get_tasks`、`Task_get_recent_tasks` 與 `Scene_start_activity_from_recents` 完成切換（避免 `IntentBallHelper` mutex 死鎖，且正確由 vtable 單次釋放 `RVec<Unique<T>>`）。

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
| 設定掛載點 | 需 `com.miui.securitycenter` 的 `entity_config.xml` 內含 `SecurityCenterGlobalDock` |
| 實測環境 | `peridot`、Android 17、`OS4.0.5.0.XNPCNXM`、KernelSU + Zygisk Next `1.5.2` |
| 共存性 | 與 `fix_predictive_back` 完全相容（無重疊的 inline hook） |
| 不適用 | HyperOS 1 / 2 / 3（Java 桌面）、其他品牌 ROM、`armeabi-v7a`、`x86_64` |

## 安裝方式

1. 確認已安裝並啟用 **Zygisk Next v1.5.2+**（Magisk 用戶請關閉內建 Zygisk）。
2. 前往 [Releases](https://github.com/KonAyame774/hyperos-side-slide-prev-app/releases/latest) 下載 `hyperos-side-slide-prev-app-v*.zip`。
3. 在 KernelSU、APatch 或 Magisk App 中刷入（不支援 Recovery 刷入）。
4. **重新啟動手機**（`hyos_spawner` 會在開機時載入 `zn_modules.txt` 模組）。
5. 前往 **系統導航方式 → 全螢幕手勢 → 快捷功能 → 側滑停頓叫出功能**，選擇 **返回上個應用程式**。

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

- [Dr-TSNG/ZygiskNext](https://github.com/Dr-TSNG/ZygiskNext)（`zygisk_next_api.h` 與 HyOS Runtime API）

## 授權條款

以 [GNU General Public License v3.0](LICENSE) 授權。
