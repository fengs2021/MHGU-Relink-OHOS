# PC/Switch 原生游戏 → HarmonyOS NEXT 移植方法论

> 从 MHGU-Relink（Switch 静态重编译 → 鸿蒙原生移植）实战中沉淀的完整经验，
> 面向下一个同类项目。平台专属小坑见 [ohos/docs/ohos-pitfalls.md](ohos-pitfalls.md)，
> 本文管全局：**怎么动手、按什么顺序、踩哪些坑、怎么调试、怎么出包**。

## 0. 总原则

1. **运行时零改动，桥接层收敛**。游戏内核/逻辑一行不动，所有平台差异都压进
   `ohos/<proj>-bridge/`（native 桥接）+ `ohos/<proj>-hap/`（ArkTS 壳）两个目录。
   上游同步时冲突面最小。
2. **一条可信构建链**。从第一天就收敛成单一入口脚本（本项目 `scripts/mhgu-build.sh`），
   做到：单一来源 rsync、逐级验证（源码 mtime ≤ .o、undefined 符号对照 baseline、
   二进制特征串检查）、任一步失败立即停。**绝不产出"看着新、里面旧"的包**。
3. **每个坑都落文档**。调试结束当天把坑写进 docs（本文 + pitfalls），
   脚本固化在 scripts/。下次项目直接抄结构。
4. **探针先行，改码后置**。渲染/输入/音频异常先用一次性探针（env 开关 + 日志落盘）拿数据，
   数据推翻假设就换方向，禁止同一思路反复死循环。

## 1. 架构分层（新项目照抄这个骨架）

```
ohos/
├── <proj>-hap/            # ArkTS 壳（HAP 工程）
│   └── entry/src/main/
│       ├── ets/entryability/EntryAbility.ets   # 沉浸式全屏/返回键
│       ├── ets/pages/Index.ets                 # XComponent + 文件授权/引导 UI
│       ├── ets/common/                         # 配置同步、云备份等 ArkTS 侧逻辑
│       ├── cpp/                                # NAPI 入口（minimal）
│       ├── native/                             # 预编译 so（libc++_shared + 游戏核心 so）
│       └── module.json5                        # XComponent type=node、权限
├── native-bridge/          # C/C++ 桥接层（本项目的重心）
│   ├── core_entry.cpp      # NAPI ↔ SDL/core 的总入口
│   ├── ohos_gamepad.cpp    # GameControllerKit → SDL 虚拟手柄
│   ├── ohos_inputmethod.cpp# InputMethod C API → 文本输入
│   └── build_*.sh          # 每个组件独立编译脚本
├── sdl3-ohos-overlay/      # SDL3 OHOS 后端补丁（video/audio driver）
├── cmake/                  # OHOS 工具链文件
└── docs/                   # pitfalls、direct-read 等沉淀
```

**系统 API 选型**（全部走 C API，不走 C++/JS 包装）：
- 渲染：XComponent → OHNativeWindow → `VkSurfaceKHR`（**VK_OHOS_surface** 扩展）
- 音频：OHAudio C API（回调帧长与游戏缓冲精确对齐 `SetFrameSizeInCallback`、
  环形缓冲、underflow 返回 RESULT_INVALID —— 华为官方卡顿定位指导推荐做法）
- 手柄：GameControllerKit C API → 映射成 **VID/PID=Xbox One 的 SDL 虚拟手柄**，
  游戏内自动显示 Xbox 按键提示（免每游戏适配）
- 输入法：InputMethod C API（OH_TextEditorProxy）直连，游戏内文本框直接弹系统键盘
- 文件：picker + OH_FileShare 持久化授权，"直读模式"直接读写用户选中的真实目录
  （详见 direct-read.md；注意重装会清授权 —— pitfalls 坑 5）

## 2. 移植顺序（验证链从短到长）

| 步骤 | 验证目标 | 通过标准 |
|---|---|---|
| 1. probe HAP | XComponent+NativeWindow 通路 | 屏幕出画面（坑：XComponent `opacity(0)` 永远不上屏） |
| 2. 核心 so 空跑 | 链接/符号 | undefined 对照 baseline 全过 |
| 3. 渲染 | VK_OHOS_surface + swapchain | 游戏画面稳定 60fps，present mode 正确 |
| 4. 音频 | OHAudio 对齐 | 无杂音/underflow |
| 5. 输入 | 手柄/触屏/IME | 全按键可玩 |
| 6. 文件 | 直读模式 | 二次启动直接进游戏 |
| 7. 图标/壳打磨 | 桌面观感 | 见 §6 |

**每一步都有独立 probe HAP**（`ohos/probe-hap/` 模式）：小步验证，别等全链路通了才发现
第 1 步就有问题。

## 3. 渲染与 GPU（Maleoon 实测）

- **present mode**：VSync off 请求 `FIFO` 不可用时**优先 MAILBOX 而非 FIFO**——
  Maleoon 上 FIFO 会隔帧闪（44a8443）。
- **swapchain 4 images + 双缓冲交替**：'画了/没画'干净二值交替 = 某个 buffer 没被完整绘制，
  不是纹理问题。判读截图：中间态多=上传问题；干净交替=呈现/缓冲问题。
- **纹理上传短路是大坑**：解码视频等大纹理相邻帧差异小，任何稀疏采样 hash 会误判
  "没变"跳过上传 → 旧帧/黑帧交替（697890c/d729e79）。解码路径必须绕过全部短路。
- HDR/多 FBO 路径（compose_fb vs sc_fb[img]）每个 swapchain image 都要完整绘制。
- 调试探针 env 约定：`<PROJ>_PROBE_*=1` 输出落盘文件，hdc `shell cat` 拉回。

## 4. 输入

- **触发键走直通位通道**，不要绕 SDL axis/monitor 多层转换（cf4326f→6dd26e4→c647147
  三次返工的教训：先 LR/ZR 按位直通，最后只做物理映射交换）。
- 虚拟手柄固定 Xbox One VID/PID；触屏虚拟按键布局/预设直接复用 runtime 已有能力。
- **热插拔必须接 Kit 的设备事件**：`OH_GameDevice_DeviceEvent_GetChangedType` 的
  `OFFLINE` 事件收到后要 detach SDL 虚拟手柄（`SDL_DetachVirtualJoystick`），否则
  runtime 侧 `real_pad_connected()` 永远为真，Auto 模式触屏按键断开手柄后回不来
  （vc1000030 修复）。重连无需处理：虚拟手柄收到第一个按键/轴事件才懒挂载。

## 5. 调试纪律

1. **先确认设备上装的是哪个 versionCode**，再谈 bug（多次"复现"实为旧包）。
2. 截图用 PIL 量化（黑像素占比等），别肉眼猜。
3. 探针按方向命名（MOVIE-CAD/VIDPROBE-SHOW…），证明假设后**删除探针代码**，
   数据和脚本留 build/backup-*。
4. 用户实测反馈 > 日志推理；两条证据矛盾时先查版本/环境差异。
5. hdc 技巧：`install -r -d` 强制降级保数据；app 私有目录 shell 无权直读但
   `file recv` 可用；`shell cat > 本地文件` 拉日志。

## 6. 图标（全 PNG，别用 SVG）

OHOS SVG 渲染器两个坑：①`<image xlink:href=data:...>` 内嵌位图渲染成空白；
②背景层 SVG 不随图标格缩放（只在左上角渲染一小块）。**所以三层全部用原生 PNG**，
`$media` 名不带扩展名，同名替换即生效：
- `app_icon.png`（AppScope + entry 各一份）：512² 暗渐变 + logo 76%（桌面 + startWindowIcon）
- `app_icon_foreground.png`：logo 62% 安全区（分层前景）
- `app_icon_background.png`：渐变铺满 + 金环按整格比例（r218/512）
logo 抠底：外部 flood-fill 抠白/黑（保留字母内部填充），连通块 <100px 碎屑全删；
**只保留最大组件会误删暗色填充主体**，别那么干。

## 7. 出包与发布

- 版本号纪律：`versionCode` 每次 install -r 前必 +1（含纯资源改动）。
- 构建 → HapSigner 签名（pwsh 7 调 exe；脚本里 `$env` 要转义 `\$env`，set -u 会炸）→
  `hdc -t <ip>:45957 install -r` → `aa start` 验证。
- 发布：tag（`v<ver>-ohos.N`）+ gh release，附件 signed.hap，notes 写清根因与安装方式。
- 对外材料不出现内网 IP/自建域名（用 192.168.1.10 / example.com 占位）。

## 8. 新项目 checklist（复制即用）

- [ ] 建骨架：ohos/<proj>-hap + native-bridge + probe-hap + cmake 工具链
- [ ] 统一构建入口脚本（rsync 单源 + mtime/symbol/特征串三重验证 + fail-fast）
- [ ] 签名+装机一条命令（--ship），版本号自动 +1
- [ ] probe HAP 验证 XComponent 出图（注意 opacity(0) 坑）
- [ ] Vulkan：VK_OHOS_surface、MAILBOX fallback、纹理上传短路审计
- [ ] OHAudio 帧对齐环形缓冲；GCK 虚拟 Xbox 手柄；InputMethod 直连
- [ ] 直读模式 + 重装授权丢失预案
- [ ] 图标三层 PNG
- [ ] docs/pitfalls 持续追加，release notes 记录根因