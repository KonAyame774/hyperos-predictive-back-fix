[English](README.md) | [繁體中文](README.zh-TW.md) | **简体中文**

# HyperOS 预测性返回手势修复模块

[![Latest Release](https://img.shields.io/github/v/release/KonAyame774/hyperos-predictive-back-fix)](https://github.com/KonAyame774/hyperos-predictive-back-fix/releases/latest) [![License: GPL v3](https://img.shields.io/badge/License-GPLv3-blue.svg)](LICENSE)

一个基于 **Zygisk Next HyOS Runtime** 的原生挂钩模块，将 **HyperOS 4 Rust/Flutter 桌面（`com.miui.home`）** 过快的预测性返回手势进度、时间戳与 `triggerBack` 状态校准为 AOSP `BackTouchTracker` 标准。

## 问题根因

逆向分析 HyperOS 4 `com.miui.home` 内的 `libapp_launcher.so` 后，发现其调用 `BackMotionEvent_new` 时存在三个问题：

1. **硬编码 `100.0f` px 除数（约 `33dp`）**：仅滑动 `100px` 就直接达到 `100%` 进度（在 `1220×2712 @ 480dpi` 下约为 AOSP 的 **12.2 倍速**），轻拖即跳到约 `35%`、快甩直接撞顶 `100%`。
2. **硬编码 `frameTimeMillis = 10`**：每次移动事件的帧时间完全相同（`dt = 0`），导致 `CrossActivityBackAnimation` 与 `CrossTaskBackAnimation` 的 `ProgressVelocityTracker` 无法正确计算速度。
3. **硬编码 `triggerBack = 0`**：拖拽进度更新期间始终上报 `triggerBack = false`。

## 工作原理

HyperOS 4 的 `com.miui.home` 由 `/system_ext/bin/hyos_spawner`（`usap64`，独立于 ART/JNI）fork 创建，传统 `zygisk/` 模块无法注入其中。本模块通过 Zygisk Next 原生的 **HyOS Runtime API**（`zn_modules.txt` + `ZygiskNextHyosModule`）工作：

1. **精确作用域注入**：`zn_modules.txt` 仅将 `libfix_predictive_back.so` 加载至 `/system_ext/bin/hyos_spawner`，并在 `onAppSpecialized` 过滤 `process_name == "com.miui.home"`。
2. **免改 APK、跨更新保留的 PLT Hook（无需 `execmem`）**：
   - 在 `hyos_spawner`、`libhyper_os_flutter.so` 与 `libhyper_os_sys.dylib.so` 上挂钩 `dlopen` / `android_dlopen_ext`。
   - 当 `libapp_launcher.so` 加载时，通过 `dlsym(handle, "app_entry_point")` + `dladdr` 动态解析映射基址（即使直接从 `base.apk` 内偏移映射也能准确定位）。
   - PLT 挂钩 `BackMotionEvent_new`、`DisplayMetrics_get_metrics` 与 `Configuration_get_orientation`。
3. **AOSP `BackTouchTracker` 算法校准**：
   - 动态读取屏幕宽高、密度与方向（仅在首次获取前默认回退为 `1220×2712 @ 3.0`）。
   - 套用 AOSP `412dp` 线性距离 + `0.2f` 非线性系数（结果钳制在 `[0, 1]`）。
   - 实现向外回拉调整（`start_threshold_x` / `init_touch_x`）、`55dp` `triggerBack` 阈值（对应桌面箭头触发阈值 `dp2px(110) * 0.5f`）及取消触发时的基准点重置。
   - 使用真实的 `CLOCK_MONOTONIC` 毫秒（`uptimeMillis`）替代固定值 `10`。
   - 不挂钩采用 Rust `sret` ABI 的 `IOnBackInvokedCallback_on_back_*`。

## 兼容性

### Root 管理器

必须安装支持 `ZN_RUNTIME_HYOS`（API v1）与 `ZygiskNextModule`（API v4）的 **Zygisk Next v1.5.2+**：

| Root 管理器 | 支持状态 | 说明 |
| --- | --- | --- |
| **KernelSU / KernelSU Next** | 支持 | 需搭配 Zygisk Next |
| **APatch** | 支持 | 需搭配 Zygisk Next |
| **Magisk（26402+）** | 支持 | **必须关闭内置 Zygisk**，改用 Zygisk Next |
| Magisk 内置 Zygisk / 其他 Zygisk 分支 | 不支持 | 需支持 `zn_modules.txt` 与 `ZN_RUNTIME_HYOS` |

### 系统与设备

| 项目 | 条件 |
| --- | --- |
| 系统 / 运行环境 | 搭载 HyperOS Rust Runtime（`/system_ext/bin/hyos_spawner`）与 Rust 桌面（`libapp_launcher.so`）的 HyperOS 4 |
| 架构 | `arm64-v8a`（已启用 `-z max-page-size=16384`，兼容 4KB 与 16KB 页大小内核） |
| 已实测环境 | `peridot`、Android 17、`OS4.0.5.0.XNPCNXM`、`rust.runtime_version 3.9.0`、KernelSU + Zygisk Next `1.5.2` |
| 共存性 | 可与 `hyperos_rust_launcher_mod` 及桌面更新共存（无硬编码偏移） |
| 不适用 | HyperOS 1 / 2 / 3（传统 Java/ART 桌面）、AOSP/OneUI/ColorOS/OriginOS、`armeabi-v7a`、`x86_64` |

## 安装方法

1. 确认已安装并启用 **Zygisk Next v1.5.2+**（Magisk 用户请先关闭内置 Zygisk）。
2. 前往 [Releases](https://github.com/KonAyame774/hyperos-predictive-back-fix/releases/latest) 下载最新的 `hyperos-predictive-back-fix-v*.zip`。
3. 在 KernelSU、APatch 或 Magisk App 中刷入 ZIP（不支持 Recovery 刷入）。
4. **重启设备**（`zn-daemon` 仅在开机启动时扫描新加入的 `zn_modules.txt`）。

## 验证方法

确认 Zygisk Next 已将模块注入 `hyos_spawner`：

```sh
/data/adb/modules/zygisksu/bin/zygiskd dump-zn -sa | grep -A 3 fix_predictive_back
```

查看运行日志（`DisplayMetrics updated` 仅在分辨率或密度实际变化时输出）：

```sh
logcat -s FixPredBack
```

实际滑动返回手势时，会看到 `DisplayMetrics updated`、`back start` 以及采样的 `back move #... orig_p=... -> new_p=... trig=... t=...`。

> **备注**：目前已在 `peridot`（`OS4.0.5.0.XNPCNXM`）实机验证重启后成功注入 `hyos_spawner` 与 `com.miui.home`，并触发 `DisplayMetrics updated: 1220x2712 density=3.00`。欢迎通过 Issue 反馈不同机型在 `back start` / `back move`（尤其是短距离快甩与右侧边缘滑动）的实际日志与手感。

## 从源码构建

```sh
# 在 Termux（需安装 clang、lld、ndk-sysroot、python）或已配置 ANDROID_NDK_HOME 的 Linux/macOS 执行
python3 build.py
```

构建完成后会输出 `dist/hyperos-predictive-back-fix-v*.zip` 与 `dist/SHA256SUMS.txt`。在 Termux 下 `build.py` 会直接调用 `ld.lld` 链接，确保 `.so` 仅依赖 `liblog.so`、`libdl.so`、`libc.so` 且无 `DT_RUNPATH`。

## 致谢

- [Dr-TSNG/ZygiskNext](https://github.com/Dr-TSNG/ZygiskNext)（`zygisk_next_api.h` 与 HyOS Runtime API）
- AOSP `android.window.BackTouchTracker` 参考公式

## 开源协议

本项目基于 [GNU General Public License v3.0](LICENSE) 许可开源。
