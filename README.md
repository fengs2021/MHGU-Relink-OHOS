# MHGU Relink OHOS

**Monster Hunter Generations Ultimate（怪物猎人XX / MHGU）静态重编译版的 HarmonyOS（鸿蒙 / OpenHarmony NEXT）原生移植。**

> Switch 1.4.0 的 32 位 ARM 游戏代码由上游静态翻译成 C，本项目让同一份运行时在鸿蒙手机的 aarch64 Vulkan 上原生执行——**不是模拟器、不是安卓兼容层、不是云游戏**。

基于上游 [MHGU-Relink](https://github.com/a3905579045-alt/MHGU-Relink)（MIT）。本分支 = 上游 PC/Android 工程 + HarmonyOS 原生平台桥接。

## 下载安装

→ [Release 页面下载 HAP](https://github.com/fengs2021/MHGU-Relink-OHOS/releases)（`MHGU-OM-*.hap`）

- 适用：HarmonyOS NEXT 手机（arm64，API 21+），开启开发者模式允许侧载
- **不含任何游戏数据**：需自购 Switch 版怪物猎人XX，自行提取 `exefs/` 与 `romfs/`
- 首次启动：App 内依次选择「游戏数据文件夹」（含 exefs/romfs 的目录）和「配置文件夹」（存档/设置存这里），然后导入游戏文件（一次性，约几分钟）
- 之后从沙箱直读，romfs 12.9GB 加载约 6 秒

## 已实现（鸿蒙原生）

| 能力 | 实现方式 |
|---|---|
| 图形渲染 | XComponent → OHNativeWindow → VkSurfaceKHR（`VK_OHOS_surface`），原生 Vulkan |
| 音频 | OHAudio C API：帧对齐回调、16 槽环形缓冲、暂停恢复 Flush；实测延迟约 0.2 秒且无卡顿 |
| 手柄 | HarmonyOS GameControllerKit（API 21+）→ SDL 虚拟 Xbox 手柄；游戏内显示 Xbox 按键提示 |
| 文字输入 | HarmonyOS InputMethod C API 直连系统输入法，游戏内输入名字直接弹系统键盘 |
| 触屏按键 | 上游完整虚拟按键系统：布局编辑器（长按设置按钮）+ 21 套武器预设，与 Android 版一致 |
| 文件夹/授权 | System File Picker + `OH_FileShare` 持久化授权（卸载重装不掉授权）；配置/存档与配置文件夹双向同步 |
| 云同步 | 坚果云 WebDAV 上传/下载存档 |
| 界面 | 沉浸式全屏（无导航条白条）；返回键关闭游戏内设置面板；自动横屏 |
| 游戏内容 | 上游 15 个 Forge 模组、内置百科、Rust 联机层全部继承 |

## 为什么是「原生移植」

- 游戏代码是静态重编译的原生 aarch64 机器码，运行时直接调用鸿蒙系统 API（Vulkan / OHAudio / GameControllerKit / InputMethod / FileShare），**全程不经过 Android 兼容层**。
- SDL3 3.4.18 增加了本仓库自写的 OHOS 视频/音频后端（`ohos/sdl3-ohos-overlay/`）。

## 仓库结构

| 路径 | 内容 |
|---|---|
| `runtime/` | 上游共享运行时；`runtime/platform/ohos.c` 为鸿蒙平台层（guest 窗口、缺页处理、pread） |
| `ohos/mhgu-hap/` | HarmonyOS 应用工程（ArkTS 页面、EntryAbility、资源/图标） |
| `ohos/native-bridge/` | native 桥接层：NAPI、GameControllerKit、InputMethod、compat |
| `ohos/sdl3-ohos-overlay/` | SDL3 OHOS video/audio 后端补丁 |
| `ohos/README.md` | 鸿蒙移植详细说明与构建方式 |
| `ohos/build-scripts/` | 构建/签名/装机脚本（含本机路径的脚本不公开） |
| 其余目录 | 上游 MHGU-Relink 原样保留（PC/Android 工程、Rust 联机、模组、文档） |

## 致谢

- **[MHGU-Relink](https://github.com/a3905579045-alt/MHGU-Relink)**（MEKCCK，MIT）与其上游 **MHGURecomp**（Rokk，MIT）、**gu-native 0.1.5**（MIT）、**LAS Recomp**（MIT）——静态重编译运行时、联机层、触屏按键系统与模组；原始声明见 `THIRD_PARTY_NOTICES` 与 `docs/PROVENANCE.md`。
- **[libsdl-org/SDL](https://github.com/libsdl-org/SDL)** SDL3 3.4.18（MIT）——本仓库以 overlay 形式提供鸿蒙后端。
- **华为 OpenHarmony**：OHAudio、GameControllerKit、InputMethod、FileShare、Vulkan OHOS surface 等系统 API。
- **模组作者**：CraftWheel / KatLib / BetterBox / 猎人百科 / FF14 伤害数字 / 自动调和 / 猫饭锁定 / Key Quest Markers / Progressive Sharpen 等（随上游分发）。
- **NX2Harmony** 等鸿蒙原生移植先行者——guest 窗口映射与 XComponent 接入的参考。

## 免责声明

本仓库及 Release **不含任何 Monster Hunter 游戏资源、ROM、密钥、存档或原版数据**。请自行拥有正版游戏并完成提取。本项目仅供学习研究。

## 许可

MIT，见 `LICENSE`。上游版权与第三方许可见 `THIRD_PARTY_NOTICES`。
