# MHGU Relink — HarmonyOS (OHOS) 移植

Monster Hunter Generations Ultimate（Switch 1.4.0）静态重编译版到 HarmonyOS NEXT（aarch64）的原生移植，基于 [a3905579045-alt/MHGU-Relink](https://github.com/a3905579045-alt/MHGU-Relink)。

## 功能

- 原生 Vulkan 渲染：XComponent → OHNativeWindow → VkSurfaceKHR（VK_OHOS_surface 扩展）
- 原生音频：OHAudio C API——回调帧长与 SDL 缓冲精确对齐（SetFrameSizeInCallback）、16 槽环形缓冲、underflow 返回 RESULT_INVALID（华为《播放卡顿、杂音定位指导》推荐做法）
- 蓝牙/USB 手柄：GameControllerKit C API → SDL 虚拟手柄（VID/PID 为 Xbox One，游戏内显示 Xbox 按键提示）
- 系统输入法：InputMethod C API（OH_TextEditorProxy）直连，游戏内文本输入直接弹系统键盘
- 触屏虚拟按键：布局编辑器 + 21 套武器预设（runtime 自带，与 Android 版一致）
- **直读模式（默认）**：游戏文件与配置文件都直接读写玩家选中的文件夹，不复制进沙箱
  - 前提是所选目录是真实路径（如 `Download/MHGU`）；应用外置数据区那种文件服务虚拟路径原生 `open()` 会 EPERM
  - 每次启动写 `files/direct_probe.log`，用原生 `stat/fopen/opendir` 验证可读性
  - 详见 [ohos/docs/direct-read.md](docs/direct-read.md) 与 [ohos/docs/ohos-pitfalls.md](docs/ohos-pitfalls.md)
- romfs 目录索引缓存：首次全量 walk 之后写入 `romfs_index.cache`，后续启动约 1 秒（`MHGU_ROMFS_INDEX=0` 可关闭）
- 启动两步引导（配置文件夹 → 游戏文件夹），之后每次打开直接进游戏
- 存档/配置直接落在所选配置文件夹；WebDAV 云备份（坚果云）
- 沉浸式全屏；返回键 = 关闭游戏内设置面板

## 致谢

- **[MHGU-Relink](https://github.com/a3905579045-alt/MHGU-Relink)**（MEKCCK，MIT）—— 本仓库的全部基础：Switch 静态重编译运行时（内核/svc、HLE、NVN→Vulkan、触屏虚拟按键、布局编辑器与预设、Forge 模组框架、百科）、Rust 联机层、WebDAV 与全部上游文档。OHOS 移植只做平台桥接，游戏运行时零改动逻辑直接继承。
  - MHGU-Relink 由 **MHGURecomp**（Rokk，MIT）与 **gu-native 0.1.5**（MIT）合并而成，派生自 **LAS Recomp**（MIT）；原始致谢见上游 THIRD_PARTY_NOTICES 与 docs/PROVENANCE.md。本移植同样只基于 MIT 部分。
- **[libsdl-org/SDL](https://github.com/libsdl-org/SDL)** — SDL3 3.4.18（MIT）。`ohos/sdl3-ohos-overlay/` 提供 OHOS 视频与音频后端补丁。
- **华为 OpenHarmony 系统 API**：OHAudio（含音频工作组 native_audio_resource_manager）、GameControllerKit（game_pad/game_device）、InputMethod C API（inputmethod_controller_capi）、OH_FileShare 持久化授权、Vulkan `VK_OHOS_surface` 扩展
- **MHGU-CraftWheel / KatLib / BetterBox / 猎人百科 / FF14 伤害数字 / 自动调和 / 猫饭锁定 / Key Quest Markers / Progressive Sharpen 等模组** — 随上游一同分发，感谢各自作者

## 免责声明

本仓库及 Release **不含任何 Monster Hunter 游戏资源、密钥、存档或原版数据**。需要自行拥有 Switch 版游戏并完成提取（exefs / romfs）。仅供学习研究。

## 目录

| 路径 | 内容 |
|---|---|
| `ohos/mhgu-hap/` | HarmonyOS HAP 工程：ArkTS 前端（文件夹选择/授权/同步/云备份）、EntryAbility（沉浸式/返回键）、触屏桥接 |
| `ohos/native-bridge/` | native 桥接：core_entry（NAPI→SDL/core_gamepad/core_ime）、OHAudio 后端配合、GameControllerKit、InputMethod、compat |
| `ohos/sdl3-ohos-overlay/` | SDL3 OHOS 后端补丁（video/audio driver，覆盖到解压后的 SDL3-3.4.18 源码树） |
| `ohos/build-scripts/` | 编译与链接脚本（runtime、gamelib、SDL、HAP） |

## OHOS 构建

环境：HarmonyOS SDK（native aarch64 toolchain，API 21+ 的 GameControllerKit 需要）+ Node/hvigor + 签名证书。`ohos/native-bridge/` 内含全部编译脚本，脚本内的 SDK 路径按本机调整。
