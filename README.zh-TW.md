[English](README.md) | **繁體中文** | [简体中文](README.zh-CN.md)

# HyperOS 預測性返回手勢修正模組

[![Latest Release](https://img.shields.io/github/v/release/KonAyame774/hyperos-predictive-back-fix)](https://github.com/KonAyame774/hyperos-predictive-back-fix/releases/latest) [![License: GPL v3](https://img.shields.io/badge/License-GPLv3-blue.svg)](LICENSE)

一個基於 **Zygisk Next HyOS Runtime** 的原生掛鉤模組，將 **HyperOS 4 Rust/Flutter 桌面（`com.miui.home`）** 過快的預測性返回手勢進度、時間戳與 `triggerBack` 狀態校準為 AOSP `BackTouchTracker` 標準。

## 問題根因

逆向分析 HyperOS 4 `com.miui.home` 內的 `libapp_launcher.so` 後，發現其呼叫 `BackMotionEvent_new` 時存在三個問題：

1. **硬編碼 `100.0f` px 除數（約 `33dp`）**：僅滑動 `100px` 就直接達到 `100%` 進度（在 `1220×2712 @ 480dpi` 下約為 AOSP 的 **12.2 倍速**），微拖即跳到約 `35%`、快甩直接撞頂 `100%`。
2. **硬編碼 `frameTimeMillis = 10`**：每次移動事件的幀時間完全相同（`dt = 0`），導致 `CrossActivityBackAnimation` 與 `CrossTaskBackAnimation` 的 `ProgressVelocityTracker` 無法正確計算速度。
3. **硬編碼 `triggerBack = 0`**：拖曳進度更新期間一律回報 `triggerBack = false`。

## 運作原理

HyperOS 4 的 `com.miui.home` 由 `/system_ext/bin/hyos_spawner`（`usap64`，獨立於 ART/JNI）fork 產生，傳統 `zygisk/` 模組無法注入其中。本模組透過 Zygisk Next 原生的 **HyOS Runtime API**（`zn_modules.txt` + `ZygiskNextHyosModule`）運作：

1. **精準作用域注入**：`zn_modules.txt` 僅將 `libfix_predictive_back.so` 載入 `/system_ext/bin/hyos_spawner`，並於 `onAppSpecialized` 篩選 `process_name == "com.miui.home"`。
2. **免改 APK、跨更新保留的 PLT Hook（無需 `execmem`）**：
   - 在 `hyos_spawner`、`libhyper_os_flutter.so` 與 `libhyper_os_sys.dylib.so` 上掛鉤 `dlopen` / `android_dlopen_ext`。
   - 當 `libapp_launcher.so` 載入時，以 `dlsym(handle, "app_entry_point")` + `dladdr` 動態取得映射基底位址（即使直接從 `base.apk` 內偏移映射也能正確定位）。
   - PLT 掛鉤 `BackMotionEvent_new`、`DisplayMetrics_get_metrics` 與 `Configuration_get_orientation`。
3. **AOSP `BackTouchTracker` 演算法校準**：
   - 動態讀取螢幕寬高、密度與方向（僅在首次取得前預設回退為 `1220×2712 @ 3.0`）。
   - 套用 AOSP `412dp` 線性距離 + `0.2f` 非線性係數（結果限制於 `[0, 1]`）。
   - 實作向外回拉調整（`start_threshold_x` / `init_touch_x`）、`55dp` `triggerBack` 閾值（對應桌面箭頭觸發門檻 `dp2px(110) * 0.5f`）與取消觸發時的基準點重設。
   - 以真實的 `CLOCK_MONOTONIC` 毫秒（`uptimeMillis`）取代固定值 `10`。
   - 不掛鉤採用 Rust `sret` ABI 的 `IOnBackInvokedCallback_on_back_*`。

## 相容性

### Root 管理器

必須安裝支援 `ZN_RUNTIME_HYOS`（API v1）與 `ZygiskNextModule`（API v4）的 **Zygisk Next v1.5.2+**：

| Root 管理器 | 支援狀態 | 說明 |
| --- | --- | --- |
| **KernelSU / KernelSU Next** | 支援 | 需搭配 Zygisk Next |
| **APatch** | 支援 | 需搭配 Zygisk Next |
| **Magisk（26402+）** | 支援 | **必須關閉內建 Zygisk**，改裝 Zygisk Next |
| Magisk 內建 Zygisk / 其他 Zygisk 分支 | 不支援 | 需支援 `zn_modules.txt` 與 `ZN_RUNTIME_HYOS` |

### 系統與裝置

| 項目 | 條件 |
| --- | --- |
| 系統 / 執行環境 | 搭載 HyperOS Rust Runtime（`/system_ext/bin/hyos_spawner`）與 Rust 桌面（`libapp_launcher.so`）的 HyperOS 4 |
| 架構 | `arm64-v8a`（已啟用 `-z max-page-size=16384`，相容 4KB 與 16KB 頁大小核心） |
| 已實測環境 | `peridot`、Android 17、`OS4.0.5.0.XNPCNXM`、`rust.runtime_version 3.9.0`、KernelSU + Zygisk Next `1.5.2` |
| 共存性 | 可與 `hyperos_rust_launcher_mod` 及桌面更新共存（無硬編碼偏移） |
| 不適用 | HyperOS 1 / 2 / 3（傳統 Java/ART 桌面）、AOSP/OneUI/ColorOS/OriginOS、`armeabi-v7a`、`x86_64` |

## 安裝方式

1. 確認已安裝並啟用 **Zygisk Next v1.5.2+**（Magisk 用戶請先關閉內建 Zygisk）。
2. 前往 [Releases](https://github.com/KonAyame774/hyperos-predictive-back-fix/releases/latest) 下載最新的 `hyperos-predictive-back-fix-v*.zip`。
3. 在 KernelSU、APatch 或 Magisk App 中刷入 ZIP（不支援 Recovery 刷入）。
4. **重新開機**（`zn-daemon` 僅於開機啟動時掃描新加入的 `zn_modules.txt`）。

## 驗證方式

確認 Zygisk Next 已將模組注入 `hyos_spawner`：

```sh
/data/adb/modules/zygisksu/bin/zygiskd dump-zn -sa | grep -A 3 fix_predictive_back
```

查看運行日誌（`DisplayMetrics updated` 僅於解析度或密度實際變更時輸出）：

```sh
logcat -s FixPredBack
```

實際操作返回手勢時，會看到 `DisplayMetrics updated`、`back start` 以及取樣的 `back move #... orig_p=... -> new_p=... trig=... t=...`。

> **備註**：目前已在 `peridot`（`OS4.0.5.0.XNPCNXM`）實機驗證重開機後成功注入 `hyos_spawner` 與 `com.miui.home`，並觸發 `DisplayMetrics updated: 1220x2712 density=3.00`。歡迎透過 Issue 回報不同機型在 `back start` / `back move`（特別是短距離快甩與右側邊緣滑動）的實際日誌與手感。

## 從原始碼建置

```sh
# 於 Termux（需安裝 clang、lld、ndk-sysroot、python）或已設定 ANDROID_NDK_HOME 的 Linux/macOS 執行
python3 build.py
```

建置完成後會輸出 `dist/hyperos-predictive-back-fix-v*.zip` 與 `dist/SHA256SUMS.txt`。在 Termux 下 `build.py` 會直接呼叫 `ld.lld` 連結，確保 `.so` 僅依賴 `liblog.so`、`libdl.so`、`libc.so` 且無 `DT_RUNPATH`。

## 致謝

- [Dr-TSNG/ZygiskNext](https://github.com/Dr-TSNG/ZygiskNext)（`zygisk_next_api.h` 與 HyOS Runtime API）
- AOSP `android.window.BackTouchTracker` 參考公式

## 授權條款

本專案採用 [GNU General Public License v3.0](LICENSE) 授權。
