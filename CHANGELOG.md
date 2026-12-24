# Changelog

## v1.0.0

### English
- Initial public release packaged as a flashable KernelSU / APatch / Magisk module (requires **Zygisk Next v1.5.2+** with HyOS Runtime API v1).
- PLT-hooks `dlopen` / `android_dlopen_ext` in `/system_ext/bin/hyos_spawner`, `libhyper_os_flutter.so`, and `libhyper_os_sys.dylib.so`, then PLT-hooks `BackMotionEvent_new`, `DisplayMetrics_get_metrics`, and `Configuration_get_orientation` inside `libapp_launcher.so` (`com.miui.home`).
- Calibrates predictive back gesture progress to AOSP `BackTouchTracker` (`412dp` linear threshold + `0.2f` non-linear factor), restores monotonic `CLOCK_MONOTONIC` timestamps (`uptimeMillis`), handles outward reversal reset, and sets `triggerBack` at `55dp`.
- Deduplicates `DisplayMetrics updated` log entries so they only print when resolution or density changes.
- Includes `build.py` (supports Termux native `clang` + `ld.lld` with zero `DT_RUNPATH` and `ANDROID_NDK_HOME`), `update.json`, 16KB page-size alignment (`-z max-page-size=16384`), and trilingual READMEs (English / 繁體中文 / 简体中文).

### 繁體中文
- 首次公開發布，打包為可直接刷入的 KernelSU / APatch / Magisk 模組（需搭配支援 HyOS Runtime API v1 的 **Zygisk Next v1.5.2+**）。
- 於 `/system_ext/bin/hyos_spawner`、`libhyper_os_flutter.so` 與 `libhyper_os_sys.dylib.so` PLT 掛鉤 `dlopen` / `android_dlopen_ext`，並在 `com.miui.home` 載入 `libapp_launcher.so` 後掛鉤 `BackMotionEvent_new`、`DisplayMetrics_get_metrics` 與 `Configuration_get_orientation`。
- 依據 AOSP `BackTouchTracker`（`412dp` 線性閾值 + `0.2f` 非線性係數）校準返回進度、還原 `CLOCK_MONOTONIC` 單調時間戳、支援向外回拉重設與 `55dp` `triggerBack` 判斷。
- 修正 `DisplayMetrics updated` 重複日誌，僅在解析度或密度實際變更時輸出。
- 內附 `build.py`（支援 Termux 原生零 `DT_RUNPATH` 建置與 `ANDROID_NDK_HOME`）、`update.json`、16KB 頁對齊（`-z max-page-size=16384`）以及三語說明文件。

### 简体中文
- 首次公开发布，打包为可直接刷入的 KernelSU / APatch / Magisk 模块（需搭配支持 HyOS Runtime API v1 的 **Zygisk Next v1.5.2+**）。
- 在 `/system_ext/bin/hyos_spawner`、`libhyper_os_flutter.so` 与 `libhyper_os_sys.dylib.so` PLT 挂钩 `dlopen` / `android_dlopen_ext`，并在 `com.miui.home` 加载 `libapp_launcher.so` 后挂钩 `BackMotionEvent_new`、`DisplayMetrics_get_metrics` 与 `Configuration_get_orientation`。
- 依据 AOSP `BackTouchTracker`（`412dp` 线性阈值 + `0.2f` 非线性系数）校准返回进度、还原 `CLOCK_MONOTONIC` 单调时间戳、支持向外回拉重置与 `55dp` `triggerBack` 判断。
- 修复 `DisplayMetrics updated` 重复日志，仅在分辨率或密度实际变化时输出。
- 内置 `build.py`（支持 Termux 原生零 `DT_RUNPATH` 构建与 `ANDROID_NDK_HOME`）、`update.json`、16KB 页对齐（`-z max-page-size=16384`）以及三语说明文档。
