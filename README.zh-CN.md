[English](README.md) | [繁體中文](README.zh-TW.md) | **简体中文**

# HyperOS 侧滑停顿返回上一个应用

[![Latest Release](https://img.shields.io/github/v/release/KonAyame774/hyperos-side-slide-prev-app)](https://github.com/KonAyame774/hyperos-side-slide-prev-app/releases/latest) [![License: GPL v3](https://img.shields.io/badge/License-GPLv3-blue.svg)](LICENSE)

专为 **HyperOS 4 Rust/Flutter 桌面（`com.miui.home`）** 打造的 **Zygisk Next HyOS Runtime** 模块，可在 **侧滑停顿呼出功能** 菜单中加入 **“返回上一个应用”** 选项，侧滑停顿并松手后即可切换回上一个应用。

<p align="center">
  <img src="assets/demo-mockup.gif" width="420" alt="侧滑停顿返回上一个应用示意动画" />
</p>

## 功能特性

- 直接在 **系统导航方式 → 全面屏手势 → 快捷功能 → 侧滑停顿呼出功能**（`Settings.Global.SideSlideHold`）添加 `QuickSwitchLastApp` 选项。
- 随系统语言自动显示名称：
  - 繁体中文（`zh-Hant` / `TW` / `HK` / `MO`）：`返回上個應用程式`
  - 简体中文（`zh`）：`返回上一个应用`
  - 其他语言：`Switch to previous app`
- 复用原生 `IntentBall`（超级小爱灵感球）手势路径，**不会唤醒超级小爱**。
- 停顿触发时提供震动反馈，并阻断原本的返回手势。
- 松手（`ACTION_UP`）后切换回上一个标准应用（跳过 PiP / Freeform 窗口）。
- 若手势取消（`ACTION_CANCEL`）或向屏幕边缘回拉（pull-back-to-cancel），不会误切换应用。
- **自定义无极停顿触发时间（`50~2000 ms`，默认 `250 ms`）**：改善原生灵感球路径仅 `50 ms` 容易误触的问题，通过 `Settings.Global.side_slide_prev_app_delay_ms` 免重启即时生效，且不影响原生超级小爱与侧边工具箱。
  - 内置 **MIUIX × WebGL2 液态玻璃离线 WebUI**（支持 KernelSU / KernelSU Next / APatch / KSUWebUI / MMRL），提供 1 ms 无极胶囊滑杆、点击数字直接输入、快速预设、按住手感测试区、系统完整版本实时读取、主题／关于子页面与系统原生返回整合；Magisk 用户另附 **`action.sh`** 一键循环切换预设。
- 停顿时在展开的黑色返回手势气泡内显示 MIUI 10 风格的上个应用圆角矩形（squircle）图标预览，配合平滑淡入/弹出动画与 8 项 LRU 位图缓存（可通过 WebUI 或 `Settings.Global.side_slide_prev_app_show_icon` `0`/`1` 免重启实时开关，关闭后恢复 v1.0 原生返回箭头样式）。
  - 完整图标加载管线：支持 MIUI 主题图标（`miui_mod_icons`）、`TaskDescription` 内存图标、位图 PNG/WebP/JPEG、`<adaptive-icon>`、嵌套 `<inset>`/`<scale>`/`<bitmap>`/`<shape>`/`<layer-list>`/`<selector>`/`<color>`、纯 `<vector>` 矢量 XML（通过 `RustCanvas_init_raster` + `Path_*` 离屏绘制）以及 split APK（`SafeOwnedAssetManager` + `Resources_with_configuration`）。
- **【实验性功能／未经实机测试】** 针对超级小爱（`com.miui.voiceassist`）或手机管家（`com.miui.securitycenter`）版本较旧而隐藏“侧滑停顿呼出功能”的澎湃 OS 4 Rust 桌面机型，尝试通过绕过 `ShortcutKeyWakeUpVersion` / `support_slide_side_hold` 门槛并回退至 `com.miui.home` 的 `entity_config.xml` 来强制解锁选项（尚未在旧版系统 App 环境下实机测试）。
- 通过 `mlock()` 锁定 inline hook 页面，并配合由 GOT PLT hook 触发的限速自愈机制，防止小米 UMMS `madvise(MADV_DONTNEED)` 抹除已注入的选项与手势挂钩。

## 工作原理

由于 HyperOS 4 的 `com.miui.home` 由 `/system_ext/bin/hyos_spawner` 启动（独立于 ART/JNI），传统 `zygisk/` 模块不会注入。本模块采用 Zygisk Next 原生 **HyOS Runtime API**（`zn_modules.txt` + `ZygiskNextHyosModule`）：

1. **精准注入**：通过 `zn_modules.txt` 仅注入 `/system_ext/bin/hyos_spawner`，并在 `onAppSpecialized` 过滤 `process_name == "com.miui.home"`。
2. **更新安全的符号解析**：
   - 在 `hyos_spawner`、`libhyper_os_flutter.so` 与 `libhyper_os_sys.dylib.so` PLT 挂钩 `dlopen` / `android_dlopen_ext`。
   - 通过 `.gnu_debugdata` 动态匹配内部 Rust 函数（`load_app_config`、`read_from_settings`、`start_voice_service`、`IntentBallPauseDetector::reset`、`on_swipe_start`、`on_swipe_process`、`calculate_positions`、`PathArrowProxy::draw`、`BitmapArrowProxy::draw`、`get_resources`），支持直接以系统 `/system/lib64/liblzma.so`（7-Zip `XzUnpacker_*`）解压 `base.apk` 内嵌 `libapp_launcher.so`，不硬编码偏移地址或 crate hash。
3. **设置菜单注入**：
   - 在 `nav_app_config_load_helper::load_app_config` 查询 `com.miui.securitycenter`（`SecurityCenterGlobalDock`）时，扩展目标列表加入 `|QuickSwitchLastApp`。
   - 在 `libapp_launcher.so` PLT 挂钩 `AXMLParser_*` 动态插入合成 `<entity>` 节点（`triggerType="SideSlideHold"`、`regionType="all"`）。
   - 在 `libapp_launcher.so` 与 `libresources_frb.so` PLT 挂钩 `Resources_get_identifier*` / `Resources_get_text*` 提供多语言标题。
4. **手势拦截与切换**：
   - 挂钩 `SideSlideHoldAction::read_from_settings`（配合 `settings_global_get_string` PLT 观察），使 `QuickSwitchLastApp` 模拟 `IntentBall` 行为且不影响设置页勾选状态。
   - 挂钩 `intent_ball_helper::start_voice_service` 阻止小爱启动，通过自 `content_resolver_new` 安全保存的堆上 `Arc<Runtime>` 指针触发 `HapticFeedback_perform_ext_haptic_feedback` 震动反馈，并在独立后台线程延迟 `25ms` 后调用 `Task_get_tasks`、`Task_get_recent_tasks` 与 `Scene_start_activity_from_recents` 完成切换（避免 `IntentBallHelper` mutex 死锁，并正确由 vtable 单次释放 `RVec<Unique<T>>`）。
5. **返回气泡图标预览与 Hook 持久化**：
   - Inline 挂钩 `GestureInputBackHelper::on_swipe_start`、`on_swipe_process`、`GestureBackArrowView::calculate_positions`、`PathArrowProxy::draw` 与 `BitmapArrowProxy::draw`，在后台线程预载上个应用图标、停顿时展开气泡、支持回拉取消，并绘制 squircle 图标（或带背景色 `⇄` 回退图标）。
   - 通过 `get_resources` 读取应用资源（split APK 自动以 `SafeOwnedAssetManager` + `Resources_with_configuration` 回退重试），以纯 C 直接解析二进制 AXML 并调用 `RustCanvas_init_raster` + `Path_*` 离屏渲染 `<vector>` / `<shape>`（零 `libm.so` 依赖）。
   - 以 `mlock()` 锁住所有 inline hook 所在的代码页，并从常驻的 `rw-p` GOT PLT hook 进行限速检查与自动修复，防止 `madvise(MADV_DONTNEED)` 还原补丁。

## 兼容性

### Root 管理器

需安装 **Zygisk Next v1.5.2+**（支持 `ZN_RUNTIME_HYOS` API v1 与 `ZygiskNextModule` API v4）：

| Root 管理器 | 状态 | 备注 |
| --- | --- | --- |
| **KernelSU / KernelSU Next** | 支持 | 需搭配 Zygisk Next |
| **APatch** | 支持 | 需搭配 Zygisk Next |
| **Magisk（v20.4+）** | 支持 | **需关闭内置 Zygisk** 并改用 Zygisk Next |
| Magisk 内置 Zygisk / 其他分支 | 不支持 | 需支持 `zn_modules.txt` 与 `ZN_RUNTIME_HYOS` |

**不需要** LSPosed。

### 系统与设备

| 项目 | 需求 |
| --- | --- |
| 系统版本 | 仅限 HyperOS 4 且含 Rust Runtime（`/system_ext/bin/hyos_spawner`）与 Rust 桌面（`libapp_launcher.so`） |
| 架构 | `arm64-v8a`（已设置 `-z max-page-size=16384`，兼容 4KB 与 16KB 页大小内核） |
| 设置挂载点 | 优先使用 `com.miui.securitycenter` 的 `entity_config.xml`（`SecurityCenterGlobalDock`），并内置**实验性（未经实机测试）**的 `Bundle_get_i32` 门槛绕过与 `com.miui.home` `entity_config.xml` 回退注入 |
| 实测环境 | `peridot`、Android 17、`OS4.0.5.0.XNPCNXM`、KernelSU + Zygisk Next `1.5.2` |
| 共存性 | 与 `fix_predictive_back` 完全兼容（无重叠的 inline hook） |
| 不适用 | HyperOS 1 / 2 / 3（Java 桌面）、其他品牌 ROM、`armeabi-v7a`、`x86_64` |

## 安装方式

1. 确认已安装并启用 **Zygisk Next v1.5.2+**（Magisk 用户请关闭内置 Zygisk）。
2. 前往 [Releases](https://github.com/KonAyame774/hyperos-side-slide-prev-app/releases/latest) 下载 `hyperos-side-slide-prev-app-v*.zip`。
3. 在 KernelSU、APatch 或 Magisk App 中刷入（不支持 Recovery 刷入）。
4. **重启手机**（`hyos_spawner` 会在开机时加载 `zn_modules.txt` 模块）。
5. 前往 **系统导航方式 → 全面屏手势 → 快捷功能 → 侧滑停顿呼出功能**，选择 **返回上一个应用**。
6. *（可选）* 在 KernelSU / APatch 打开本模块的 **WebUI**（或在 Magisk 点击 **Action**，或执行 `settings put global side_slide_prev_app_delay_ms <ms>`）即可无极微调停顿时间（`50~2000 ms`，免重启立即生效）。

## 验证命令

确认 Zygisk Next 已注入模块至 `hyos_spawner`：

```sh
/data/adb/modules/zygisksu/bin/znctl dump-zn -sa | grep -A 3 hyperos_side_slide_prev_app
```

查看运行日志：

```sh
logcat -s SideSlidePrevApp
```

## 从源码构建

```sh
# 可在 Termux（需 clang、lld、ndk-sysroot、python）或设置 ANDROID_NDK_HOME 的 Linux/macOS 环境构建
python3 build.py
```

构建产物位于 `dist/hyperos-side-slide-prev-app-v*.zip` 与 `dist/SHA256SUMS.txt`。在 Termux 构建时会直接调用 `ld.lld`，确保 `.so` 仅依赖 `liblog.so`、`libdl.so`、`libc.so` 且无 `DT_RUNPATH`。

## 致谢

- [compose-miuix-ui/miuix](https://github.com/compose-miuix-ui/miuix)（Apache-2.0 — MIUIX 设计规范、组件与悬浮底栏视觉准则）
- [Kyant0/AndroidLiquidGlass](https://github.com/Kyant0/AndroidLiquidGlass)（Apache-2.0 — 液态玻璃折射／色散／高光 Shader 与弹簧阻尼物理，已移植为 WebGL2）
- [tiann/KernelSU](https://github.com/tiann/KernelSU)（GPL-3.0 — WebUI Shell 桥接、安全边距、预测性返回栈与外层液态玻璃参数）
- [1812z/HyperIsland](https://github.com/1812z/HyperIsland)（GPL-3.0 — 悬浮胶囊比例与拖动形变手感参考，未包含源码）
- [LSPosed/LSPosed](https://github.com/LSPosed/LSPosed)（仅界面排版灵感参考，未包含源码或二进制文件）
- [Dr-TSNG/ZygiskNext](https://github.com/Dr-TSNG/ZygiskNext)（HyOS Runtime API v1 运行时兼容）

完整版权声明与第三方许可信息请参阅 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) 与 [LICENSES/Apache-2.0.txt](LICENSES/Apache-2.0.txt)。

> **免责声明**：本项目为独立开发的开源项目，与小米科技（Xiaomi / HyperOS / MIUI）无任何关联或赞助关系。

## 许可证

基于 [GNU General Public License v3.0](LICENSE) 许可。
