**English** | [繁體中文](README.zh-TW.md) | [简体中文](README.zh-CN.md)

# HyperOS Predictive Back Fix

[![Latest Release](https://img.shields.io/github/v/release/KonAyame774/hyperos-predictive-back-fix)](https://github.com/KonAyame774/hyperos-predictive-back-fix/releases/latest) [![License: GPL v3](https://img.shields.io/badge/License-GPLv3-blue.svg)](LICENSE)

A **Zygisk Next HyOS Runtime** module that calibrates overly fast predictive back gesture progress, monotonic timestamps, and `triggerBack` state in the **HyperOS 4 Rust/Flutter launcher (`com.miui.home`)** to match AOSP `BackTouchTracker` thresholds.

## Root Causes

Reverse-engineering `libapp_launcher.so` inside HyperOS 4 `com.miui.home` revealed three bugs in its predictive back progress helper (`BackMotionEvent_new`):

1. **Hardcoded `100.0f` px divisor (~`33dp`)**: Reaches `100%` progress after only `100px` of swipe (~**12.2× faster** than AOSP on `1220×2712 @ 480dpi`). Small drags jump immediately to ~`35%`, and quick flicks slam straight to `100%`.
2. **Hardcoded `frameTimeMillis = 10`**: Every progress frame reports the same timestamp (`dt = 0`), breaking `ProgressVelocityTracker` in `CrossActivityBackAnimation` and `CrossTaskBackAnimation`.
3. **Hardcoded `triggerBack = 0`**: Always passes `triggerBack = false` during drag progress updates.

## How It Works

Because HyperOS 4's `com.miui.home` is forked from `/system_ext/bin/hyos_spawner` (`usap64`, independent of ART/JNI), standard `zygisk/` modules are not injected into it. This module uses Zygisk Next's native **HyOS Runtime API** (`zn_modules.txt` + `ZygiskNextHyosModule`):

1. **Scoped injection**: `zn_modules.txt` loads `libfix_predictive_back.so` exclusively into `/system_ext/bin/hyos_spawner`, and `onAppSpecialized` filters for `process_name == "com.miui.home"`.
2. **Update-safe PLT hooks (no APK patching, no `execmem`)**:
   - Hooks `dlopen` / `android_dlopen_ext` on `hyos_spawner`, `libhyper_os_flutter.so`, and `libhyper_os_sys.dylib.so`.
   - When `libapp_launcher.so` loads, resolves its exact base address via `dlsym(handle, "app_entry_point")` + `dladdr`, working even when mapped directly from inside `base.apk`.
   - PLT-hooks `BackMotionEvent_new`, `DisplayMetrics_get_metrics`, and `Configuration_get_orientation`.
3. **AOSP `BackTouchTracker` calibration**:
   - Reads live screen width, height, density, and orientation dynamically (falls back to `1220×2712 @ 3.0` only before the first `DisplayMetrics_get_metrics` call).
   - Computes progress with AOSP's `412dp` linear distance + `0.2f` non-linear factor (`clamp(progress, 0, 1)`).
   - Tracks outward swipe reversals (`start_threshold_x` / `init_touch_x`), sets `triggerBack` at `55dp` (matching the launcher arrow threshold `dp2px(110) * 0.5f`), and resets `start_threshold_x` when un-triggering.
   - Replaces constant `frameTimeMillis = 10` with real `CLOCK_MONOTONIC` milliseconds (`uptimeMillis`).
   - Leaves `IOnBackInvokedCallback_on_back_*` untouched (Rust `sret` ABI).

## Compatibility

### Root Managers

Requires **Zygisk Next v1.5.2+** with `ZN_RUNTIME_HYOS` (API v1) and `ZygiskNextModule` (API v4):

| Root Manager | Status | Notes |
| --- | --- | --- |
| **KernelSU / KernelSU Next** | Supported | With Zygisk Next installed |
| **APatch** | Supported | With Zygisk Next installed |
| **Magisk (26402+)** | Supported | **Turn off built-in Zygisk** and install Zygisk Next |
| Magisk built-in Zygisk / other Zygisk forks | Unsupported | Must support `zn_modules.txt` and `ZN_RUNTIME_HYOS` |

### Systems & Devices

| Item | Requirement |
| --- | --- |
| ROM / Runtime | HyperOS 4 with Rust Runtime (`/system_ext/bin/hyos_spawner`) and Rust launcher (`libapp_launcher.so`) |
| Architecture | `arm64-v8a` (linked with `-z max-page-size=16384` for 4KB & 16KB page kernels) |
| Tested On | `peridot`, Android 17, `OS4.0.5.0.XNPCNXM`, `rust.runtime_version 3.9.0`, KernelSU + Zygisk Next `1.5.2` |
| Coexistence | Safe alongside `hyperos_rust_launcher_mod` and launcher APK updates (no hardcoded offsets) |
| Unsupported | HyperOS 1 / 2 / 3 (Java/ART launcher), AOSP/OneUI/ColorOS/OriginOS, `armeabi-v7a`, `x86_64` |

## Installation

1. Ensure **Zygisk Next v1.5.2+** is installed and active (if on Magisk, disable built-in Zygisk).
2. Download `hyperos-predictive-back-fix-v*.zip` from [Releases](https://github.com/KonAyame774/hyperos-predictive-back-fix/releases/latest).
3. Flash the ZIP in KernelSU, APatch, or Magisk app (recovery flashing is not supported).
4. **Reboot** the device (`zn-daemon` only scans newly added `zn_modules.txt` entries during startup).

## Verification

Check that Zygisk Next injected the module into `hyos_spawner`:

```sh
/data/adb/modules/zygisksu/bin/zygiskd dump-zn -sa | grep -A 3 fix_predictive_back
```

Check runtime logs (`DisplayMetrics` is logged only when dimensions or density change):

```sh
logcat -s FixPredBack
```

Expected log lines during a gesture include `DisplayMetrics updated`, `back start`, and sampled `back move #... orig_p=... -> new_p=... trig=... t=...`.

> **Note**: On `peridot` (`OS4.0.5.0.XNPCNXM`), post-reboot injection into `hyos_spawner` and `com.miui.home` plus `DisplayMetrics updated: 1220x2712 density=3.00` have been verified live. Additional user feedback on `back start` / `back move` behavior (especially short fast flicks and right-edge swipes) is welcome via Issues.

## Building from Source

```sh
# On Termux (with clang, lld, ndk-sysroot, python) or Linux/macOS with ANDROID_NDK_HOME set
python3 build.py
```

Outputs are written to `dist/hyperos-predictive-back-fix-v*.zip` and `dist/SHA256SUMS.txt`. When built on Termux, `build.py` invokes `ld.lld` directly so the resulting `.so` only depends on `liblog.so`, `libdl.so`, and `libc.so` with zero `DT_RUNPATH`.

## Credits

- [Dr-TSNG/ZygiskNext](https://github.com/Dr-TSNG/ZygiskNext) (`zygisk_next_api.h` & HyOS Runtime API)
- AOSP `android.window.BackTouchTracker` reference math

## License

Licensed under the [GNU General Public License v3.0](LICENSE).
