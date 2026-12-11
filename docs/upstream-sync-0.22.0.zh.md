# 上游 MHGURecomp → ohos-port 同步评估（基线 0.20.5 → 0.22.0）

> 评估对象：`fengs2021/MHGU-Relink-OHOS` 分支 `ohos-port`（当前工作树）
> 上游：`morerokk/MHGURecomp` `master` @ `4fbcb55`，tag **0.22.0**（2026-12-10）
> 本文只做判定与落地方案，不改代码。

## 1. 前提与范围

本仓库的上游同步点是 `871f161`（2026-11-28，"Android: less audio and stick delay"，0.20.5 开发线），
记录在 [docs/PROVENANCE.md](PROVENANCE.md) 的「上游同步（0.20.2–0.20.5 增量，2026-11-28）」。
用户所说的 "Sync Recomp 0.20.2-0.20.5 fixes and Android latency work" 就是这一次。

从那之后上游又走了 **85 个提交**：

```
git -C MHGURecomp rev-list --count 871f161..upstream/master   # 85
git -C MHGURecomp diff --shortstat 871f161..upstream/master   # 144 files, 12212 insertions(+), 663 deletions(-)
```

其中 53 个文件在本仓库根本不存在（Android Java、adrenotools/linkernsbypass、SGSR、server/ Go 等），
真正要对撞的是 144 个中的 91 个：**21 个与基线完全相同**（可直接挑）、**27 个差异 ≤20 行**（小改）、
**22 个 21–200 行**、**21 个 >200 行**（重冲突区）。

> 行尾坑：上游这 16 个文件是 CRLF，本仓库是 LF —— `actions.c`、`dispatch.c`、`forge.c`、`hle/input.c`、
> `hle/input.h`、`hle/input_view.c`、`host_input.c`、`kernel.c`、`main.c`、`nvn/maxwell/translate.c`、
> `nvn/vulkan/device.c`、`nvn/vulkan/textures.c`、`nvn/vulkan/vk.h`、`rt.h`、`tests/test_actions.c`、`docs/STATUS.md`。
> 直接 `git cherry-pick` 会得到"整文件改写"式冲突，见第 6 节的配方。

## 2. 结论速览

| 判定 | 含义 | 件数 |
|---|---|---|
| **A** | 直接可合（hunk 干净或新文件） | 19 |
| **B** | 需手工适配（落点被 gu-native 分支改过，或要动设置三件套） | 28 |
| **C** | 鸿蒙平台层自研（不是搬提交，是照上游做法在 `platform/ohos.c` 实现） | 5 |
| **D** | 联机功能，落点在 Rust（`crates/mhgu-link` / `mhgu-hub`），C 侧只留界面 | 6 |
| **E** | 不采用 / 延后（x86、Android 专属、桌面向） | 15 |
| **M** | 合并提交，无独立内容 | 6 |
| **DOC** | 仅文档 | 6 |

其中 **7 个提交需要 `make gen`**（改动 gen.py PATCHES 或 dispatch/cpu.h，必须重生成 383 个游戏代码 .c 再重编游戏库）：
`b109b1b`、`1373663`、`990f176`、`45caebe`、`f8d96a1`、`9feec74`、`e2258fa`。

对鸿蒙最值钱的三块（都不是"顺手合一个提交"能拿到）：
1. **写时跟踪**（`3b33fca`/`f79b42f`/`63228e0`/`16148eb`/`f461327`，C 类）：渲染器不再每帧哈希纹理、拷缓冲。
   上游实测 buffer 拷贝从 160 MB/2s 降到 3.4 MB/2s、顶点缓存命中 572 次（原来 0）。鸿蒙走 mprotect 路线，
   `runtime/platform/android.c` 已有一份现成实现可抄。
2. **帧限速器**（`9ecf9ea` 的 `hle/limiter.c`，A 类可直接带）：消掉游戏限帧循环里每帧 1–2 ms 的忙等，
   对手机是少一个大核常驻、降温和省电，属"延迟/功耗"同族。
3. **启动与 mod 检查**（`c0c33f2`+`7920f93`+`c0b3079`，B 类）：直读模式下 romfs 逐文件 stat 是最慢的一环。

## 3. 逐提交判定（85 条）

| # | 提交 | 内容 | 判定 | 落点 / 适配要点 | 需 make gen |
|---|---|---|---|---|---|
| 1 | `b109b1b` | Critical Juncture 高帧率攻击窗口对齐 30fps | A | hle/atkstep.c、emtrace.c 与基线一致；host_input.c 里的调试 control 可略 | ✔ |
| 2 | `5a4a8ca` | 着色器缓存单写者 + 源码哈希(CACHE_FORMAT 2) | B | 新增 plat_lock_file（platform.h）；exec.c 冲突大，按 hunk 挑 |  |
| 3 | `691b617` | Sprint 收刀开关（默认关） | B | actions.c/h、hle/input_view.c + config/settings_panel/settings_locale 三件套 |  |
| 4 | `dbf879a` | 独立 Sheathe 动作（默认不绑） | B | 同上（actions+input_view+设置） |  |
| 5 | `19942ed` | 绑定 Menus 时自动开 ManageMenus（#479） | B | actions.c/h + 设置提示文本 |  |
| 6 | `dff70e7` | 按住收刀等招式硬直结束 | B | actions.h、hle/input_view.c，纯逻辑 |  |
| 7 | `4cdc5b5` | PR #492 合并提交 | M | 内容由 19942ed 带出 |  |
| 8 | `237ebe2` | L3/R3 狩猎行不算菜单绑定 + 设置测试走位 | B | actions.c + tests/test_settings_panel.cpp |  |
| 9 | `9be3dcf` | PR #491 合并提交 | M | 内容由 dbf879a/691b617 带出 |  |
| 10 | `c093b54` | Valor 下 Sprint/收刀立即收（不再模拟 Y） | B | actions.h、hle/input_view.c |  |
| 11 | `1f03c13` | Valor Sprint/收刀按 Y 点按播放架势 | B | 同上 |  |
| 12 | `d8626fa` | JIT（实验）开关 | E | Relink 无 JIT（PROVENANCE 已明确不采） |  |
| 13 | `589e6c0` | 游戏代码改用 SSE4.2(x86-64-v2) | E | x86 宿主专用；鸿蒙 aarch64 无关 |  |
| 14 | `1373663` | 弩炮俯仰角按 30fps 缩放 + 鼠标瞄准 | A | 新增 hle/ballista.c（Relink 缺）＋gen.py PATCHES 0x4a1894；mousecam 手工 | ✔ |
| 15 | `a87e858` | nonavx 分支合并提交 | M | — |  |
| 16 | `3b33fca` | Linux 页写跟踪(userfaultfd+PAGEMAP_SCAN)+CPU 日志 | C | 鸿蒙照 android.c 的 mprotect 版实现 plat_written_pages |  |
| 17 | `c259989` | linux.c 无警告 | E | linux 平台噪声 |  |
| 18 | `f79b42f` | 同步 userfaultfd 写跟踪 + plat_pread_guest | C | plat_pread_guest/plat_write_watch_mode 要在 ohos.c 补 |  |
| 19 | `2f5d969` | PR #501 合并提交 | M | — |  |
| 20 | `735e9f8` | gitignore 忽略旁路构建目录 | A | 一行 |  |
| 21 | `9ecf9ea` | 安卓性能低垂果实：FXAA 默认关/帧限速器/音频混音 | B | hle/limiter.c 可整文件带入（新模块）；services/audio.c 手工；FXAA 默认值鸿蒙也建议 Off |  |
| 22 | `63228e0` | 旧内核/安卓写跟踪 | C | 同 3b33fca |  |
| 23 | `16148eb` | 写跟踪再改进 | C | 同 3b33fca |  |
| 24 | `bdf0231` | 游戏代码 -O2 | A | Makefile/鸿蒙构建脚本确认 -O2 即可 |  |
| 25 | `33bc627` | 延迟补偿只信可信的命中报告 | B | net/hitsync.c、hle/equipcheck.c 几乎原样（ldn.c 侧另说） |  |
| 26 | `931a691` | forge mod 设置写不出去 | B | forge.c/overlay.cpp/services/fs.c |  |
| 27 | `f461327` | 安卓改 mprotect 写跟踪（0.21.0 花屏根因） | C | 这份实现就是鸿蒙要抄的模板 |  |
| 28 | `7920f93` | mod 归档检查结果缓存（启动提速） | B | arcmerge.c 几乎原样；romfs.c 手工 |  |
| 29 | `c0c33f2` | 开局加载时间优化（安卓尤其） | B | romfs.c 大改 + 新增 plat_list_dir；直读模式收益大 |  |
| 30 | `2e2e877` | STATUS: romfs.bin 需求 | DOC | 仅文档 |  |
| 31 | `56a3b60` | 左右摇杆死区设置（替换固定 9%） | B | config/config_store/host_input + 设置行 |  |
| 32 | `170b42e` | 菜单表：实机学到的条目 | A | hle/menuptr_table.h 直接覆盖 |  |
| 33 | `55db2e9` | FSR：迟到的 3D 留在场景里（斩龙翼膜） | A | fsr.c 单点 + exec.c 单处 hunk |  |
| 34 | `98e8dc3` | 选择窗口读哪个手柄 | B | host_input.c + 设置；鸿蒙只有 Kit 单路，价值中等 |  |
| 35 | `119c95f` | 4K 下 HUD 纵向接缝（#506） | A | exec.c 单处 hunk |  |
| 36 | `78fb362` | Prowler 回旋镖瞄准与 WeaponR 拆分（#499） | B | hle/input_view.c 逻辑 |  |
| 37 | `990f176` | 返回地址检查日志（#stack） | B | dispatch.c/cpu.h + gen.py；gen 后重生成 | ✔ |
| 38 | `45caebe` | 返回检查再加栈指针 | B | 同上 | ✔ |
| 39 | `0ecc61e` | R+X+A 单键组合（ChordRXA） | B | actions.c/h、input_view.c、设置行 |  |
| 40 | `0ca9e4d` | 长按左键采集/锻造 | B | hle/rewardbox.c 原样 + config/host_input |  |
| 41 | `602aaf1` | 解释器栈帧异常日志 | A | interp.c 仅 2 行差异 |  |
| 42 | `c65aefe` | Forge 菜单键可改绑/小键盘 0 当 Insert | E | 键鼠桌面向 |  |
| 43 | `4520018` | 手柄震动 250ms 超时自动停（#520） | B | hle/input.c + host_input.c；鸿蒙需先接 vibrator |  |
| 44 | `af83d2d` | 断线日志带时间与调用栈 | D | net/ldn.c 已是 Rust 桥，落在 crates/mhgu-link + C 界面 |  |
| 45 | `3876307` | 双屏桌面窗口（#518） | E | 手机单屏，延后 |  |
| 46 | `350543b` | forge-first 推荐文档 | DOC | 文档 |  |
| 47 | `f8d96a1` | DE 村任务加载修复 | B | dispatch.c/villagehub.c/interp.c，dispatch 手工对齐；gen | ✔ |
| 48 | `9feec74` | 某些 mod 下启动崩溃修复 | B | dispatch.c/interp.c；gen | ✔ |
| 49 | `c797afe` | 两条金手指改同一字时告警 | A | cheats.c（29 行差异） |  |
| 50 | `b7bdb71` | 一对金手指只报一次 | A | cheats.c |  |
| 51 | `71b31f1` | 日志加时间戳 | B | 需先引入 runtime/log.c/.h（Relink 现无此文件） |  |
| 52 | `9dd7909` | 水龙出水跳跃按 30fps 弧线 | A | hle/emjump.c、emtrace.c 完全一致 |  |
| 53 | `4d2afd1` | RADV 深度 pass 程序切换加屏障（#232） | A | exec.c/device.c 小 hunk；鸿蒙 GPU 无关但无害 |  |
| 54 | `0a95aee` | Linux X11 优先进 Steam/Steam Input 打标 | E | 桌面 Linux 专用 |  |
| 55 | `c0b3079` | Partial Archives 支持（nativeNX/partial） | B | romfs.c 大改 + forge.c 小改；高清材质 mod 用户价值高 |  |
| 56 | `7d681a1` | 村内走路抖动（缓存归档版） | E | 被 2011885 取代 |  |
| 57 | `a740912` | PR #532 合并提交 | M | — |  |
| 58 | `2011885` | 村内走路抖动（内存内修复 FixWalkCycle） | A | 新增 hle/walkcycle.c（Relink 缺）+ 设置行 |  |
| 59 | `2a411a9` | 气刃大回旋最后一击回归 30fps 判定 | A | atkstep.c/dummy.c 小 hunk |  |
| 60 | `77c0cb3` | 截图成功提示浮现 | E | 桌面向（F12）；手机可延后 |  |
| 61 | `82722fd` | 提示停留时间可自定 | E | 同上 |  |
| 62 | `e2258fa` | 阿克托尔尾扫不再疯狂旋转（#442） | A | emturn.c 一致 + gen.py PATCHES 0x103e0d0 | ✔ |
| 63 | `207a7d5` | 千刃龙/雌火龙母子投掷高度（#442） | A | emjump.c/emtrace.c 一致 |  |
| 64 | `6025db1` | FAQ 页 | DOC | 文档 |  |
| 65 | `4d07a89` | FAQ 链接修复 | DOC | 文档 |  |
| 66 | `9e1c4a8` | 链接 MHXX recomp | DOC | 文档 |  |
| 67 | `fc6f465` | FAQ 加日文条目 | DOC | 文档 |  |
| 68 | `f6ad442` | 安卓自定义 Vulkan 驱动（Turnip 等） | E | linker namespace/adrenotools；鸿蒙不适用 |  |
| 69 | `1b3f414` | NVN 命令缓冲余量 + 峰值日志（#537） | A | cmdbuf.c 完全一致 + exec.c 小 hunk |  |
| 70 | `2737d52` | dummy 调试特性 | A | 调试工具，可选 |  |
| 71 | `ae43a37` | 自动踢作弊者（实验） | D | config + ldn + hub，Rust 侧重写 |  |
| 72 | `1eb0692` | 相机按键（CameraLeft/Right/Up/Down） | B | actions/mousecam/设置；触屏也有用 |  |
| 73 | `4447799` | FSR FP16 开关（#529） | A | device.c 单点 |  |
| 74 | `6c81cb8` | 好友开关触发保存 | D | 设置面板 Friends 段（好友在 Rust 侧） |  |
| 75 | `88655b4` | 勿扰/隐身/集会所邀请 | D | PRESENCE 状态字节 + Rust hub |  |
| 76 | `cdede54` | hub 端把隐身玩家从应答里去掉 | D | crates/mhgu-hub |  |
| 77 | `2a1dd7c` | 安卓 import 请求路由修正 | E | Android Java 循环 |  |
| 78 | `cf9d9a2` | 驱动崩溃后自动回退系统驱动 | E | 安卓驱动；守卫思路可借鉴 |  |
| 79 | `eba0be8` | 兼容模式（ASTC/边框色/时间线信号量/robustness2） | B | device.c/textures.c/exec.c；鸿蒙 GPU 杂，价值高 |  |
| 80 | `e8fb443` | 守卫只在真正呈现后解除 | E | 安卓驱动 |  |
| 81 | `d397eab` | 无 int64 的着色器翻译（#535） | B | translate.c/exec.c 大改；部分鸿蒙 GPU 有用 |  |
| 82 | `87da286` | PR #539 合并提交 | M | — |  |
| 83 | `5db50e7` | 自定义驱动收尾 | E | 安卓 |  |
| 84 | `7ad1480` | 按代码直接进集会所（Join by code） | D | 新增 hle/autojoin.c + 游戏网络请求队列；联机用户价值高 |  |
| 85 | `4fbcb55` | Discord RPC 用游戏里的怪物/地图名 | E | 手机端无 Discord |  |

## 4. 鸿蒙平台层缺口（`runtime/platform/ohos.c`）

| hook | 上游用途 | 本仓库现状 | 归属提交 |
|---|---|---|---|
| `plat_written_pages()` | 告诉渲染器哪些 guest 页被 CPU 写过（省掉全量哈希/拷贝） | 存在但恒返回 -1（"无跟踪"） | `3b33fca` `f79b42f` `f461327` |
| `plat_write_watch_mode()` | 日志里报跟踪模式与缺页次数 | 无此函数 | `f79b42f` |
| `plat_pread_guest()` | 跟踪开启后，文件读入 guest 内存要经宿主缓冲 | 无此函数 | `f79b42f` |
| `plat_lock_file()` | 同一目录只允许一个进程写 `cache/programs.src` | 无此函数 | `5a4a8ca` |
| `plat_list_dir()` | 一次列目录拿 name/kind/size/mtime，替代逐文件 stat | 无此函数 | `c0c33f2` |

补充两条与这批提交同族、但落点在别处的：

- **音频延迟**：游戏混音走 `runtime/services/audio.c` 的 SDL 流 → 鸿蒙实际缓冲由
  `ohos/sdl3-ohos-overlay/SDL3-3.4.18/src/audio/ohos/SDL_ohosaudio.c` 决定（latency mode / 每次回调帧数）。
  上游 0.20.5 的 "less audio delay" 已在基线里，但**鸿蒙侧的 buffer 参数还没有对齐上游的量级**，
  这是"能继续合"的部分里最直接受益的一项（改 SDL 后端，不需要碰 runtime）。
- **震动**：`4520018`（震动 250 ms 超时停止）在 `hle/input.c` 层可直接合，
  但鸿蒙侧目前没有 vibrator 桥（`ohos/native-bridge` 里没有任何 vibrat 相关调用），要先接通才有意义。

## 5. 建议的落地批次

### 批次 0：准备（不改功能）
```bash
cd MHGU-Relink
git switch -c sync/recomp-0.22 ohos-port
git remote add recomp /mnt/d/Users/liqih/Documents/deepseek-harness/default-workspace/MHGURecomp
git fetch recomp refs/remotes/upstream/master:refs/heads/recomp-0.22
git config core.autocrlf false
```

### 批次 1：游戏逻辑 19 个 A（先做，风险最低，收益立刻能玩到）
高帧率判定族：`b109b1b` → `2a411a9` → `e2258fa` → `207a7d5` → `9dd7909` → `2737d52`（顺序不可乱，2a411a9 修的就是 b109b1b 的副作用）
崩溃/稳定性：`f8d96a1` → `9feec74` → `990f176` → `45caebe` → `602aaf1`
渲染小修：`55db2e9`、`119c95f`、`4447799`、`4d2afd1`、`1b3f414`
其它：`1373663`（弩炮）、`2011885`（村内走路）、`c797afe`+`b7bdb71`（金手指告警）、`170b42e`（菜单表）、`735e9f8`、`bdf0231`
这七个 gen 提交一起做，只跑一次 `make gen`。

### 批次 2：平台层（C，性能）
1. `f461327` + `android.c` 的 mprotect 引擎 → 在 `ohos.c` 实现 `plat_written_pages`/`plat_write_watch_mode`，
   并补 `plat_pread_guest`（romfs/fs 读入 guest 内存的路径要跟着改，即 `f79b42f` 的 `romfs.c`/`services/fs.c` 部分）。
2. `plat_lock_file`（`5a4a8ca`）→ 着色器缓存单写者。
3. `plat_list_dir`（`c0c33f2`）→ romfs 一次列目录。
4. `hle/limiter.c`（`9ecf9ea`）整文件带入 + `mods.h` 注册。
5. SDL_ohosaudio 缓冲/延迟模式对齐。

### 批次 3：设置类 12 个 B 合成一次改
`56a3b60`（死区）、`98e8dc3`（选设备）、`691b617`/`dbf879a`/`19942ed`/`237ebe2`/`0ecc61e`（动作）、
`1eb0692`（相机键）、`2011885` 的设置行、`eba0be8`（兼容模式开关）、`71b31f1`（日志时间戳）
→ 一次改完 `config.c/.h` + `config_store.c` + `settings_panel.cpp` + `settings_locale*.h`，
避免 12 次重编设置面板（`settings_panel.cpp` 与基线差 3862 行，是本仓库最大的冲突面）。

### 批次 4：渲染与 mod 数据路径
`5a4a8ca`（缓存哈希）、`7920f93`+`c0c33f2`+`c0b3079`（加载与 Partial Archives）、`eba0be8`+`d397eab`（兼容模式）。

### 批次 5：联机（Rust 侧）
`33bc627`（信任判定，C 侧可先合）、`af83d2d`（断线日志）、`7ad1480`（Join by code）、
`88655b4`+`cdede54`（勿扰/隐身）、`ae43a37`（自动踢）、`6c81cb8`（好友开关保存）。

## 6. 执行配方（含 CRLF 处理）

```bash
cd MHGU-Relink
# 1) 目标提交先打成 patch（git am 默认剥 CR，正好解决 16 个 CRLF 文件的整文件冲突）
git format-patch -o /tmp/sync0220 871f161..recomp-0.22 --no-renames
# 2) 逐个应用，冲突用三方合并
git am -3 --no-keep-cr /tmp/sync0220/0001-*.patch
git am --show-current-patch | head -50     # 看冲突
git checkout --theirs <file>  # 或手工解决
git am --continue
# 3) 不要的提交（E/M 类）直接跳过
git am --skip
```

判定 hunk 真伪差异时用 `git diff -w --ignore-blank-lines`，避免被行尾/缩进噪声骗。
需要 `make gen` 的提交合完后统一：

```bash
make gen GAME=<自己的 dump 目录>       # 重生成 383 个 .c
make -j$(nproc)                        # PC 侧先验
```

鸿蒙侧构建树是**副本**（`/root/build/relink`，无 .git），合完必须同步过去再出包：

```bash
rsync -a --delete MHGU-Relink/runtime/ /root/build/relink/runtime/
rsync -a MHGU-Relink/tools/ MHGU-Relink/docs/ /root/build/relink/
/root/build/relink/ohos/scripts/build-hap.sh   # 或工作区 scripts/build-mhgu-ohos.sh
```

## 7. 验证清单

| 层 | 命令 | 期望 |
|---|---|---|
| 单元 | `make test-actions test-settings test-settings-locale test-cheats test-engine-modules test-settings-panel` | 全绿 |
| 编译 | `make runtime-objs`、`make -j` | 无新警告/错误 |
| 生成 | `make gen` 后 `git status generated/` | 只有预期文件变化 |
| 鸿蒙 | `scripts/build-mhgu-ohos.sh` → `ohos/scripts/build-hap.sh` | `libmhgucore.so`/`libmhgugame.so` 链接零 undefined |
| 运行 | 60fps 打一场斩龙/黑狼鸟；村内走路；HD 材质 mod 启动计时 | 高帧率判定与 30fps 一致；启动时间下降 |

## 8. 不采用清单（附理由）

| 提交 | 理由 |
|---|---|
| `d8626fa` JIT 开关 | 本仓库无 JIT（PROVENANCE 明确不采 `fe2d11a`/`6b048fa`） |
| `589e6c0` SSE4.2 构建 | x86 宿主专用 |
| `c259989`、`0a95aee` | linux.c / X11 桌面专用 |
| `c65aefe`、`77c0cb3`、`82722fd` | 键鼠/桌面截图向，手机可延后 |
| `3876307` 双屏桌面窗口 | 手机单屏 |
| `f6ad442`、`cf9d9a2`、`e8fb443`、`5db50e7`、`2a1dd7c` | Android 自定义驱动链（adrenotools/linker ns/Java） |
| `7d681a1` | 被 `2011885` 取代 |
| `4fbcb55` | Discord RPC，手机端无客户端 |

## 9. 证据与复现

```bash
UP=/mnt/d/Users/liqih/Documents/deepseek-harness/default-workspace/MHGURecomp
git -C $UP log --oneline 871f161..upstream/master        # 85 条
git -C $UP diff --name-only 871f161..upstream/master      # 144 个文件
# 逐文件与本仓库对比（已剔除行尾噪声）
cat ../build/mhgu/sync-0220/file-overlap2.tsv             # path / in|absent / 差异行数
cat ../build/mhgu/sync-0220/commit-profile.tsv            # 逐提交冲突画像
```

中间产物：`build/mhgu/sync-0220/`（`file-overlap2.tsv`、`commit-profile.tsv`、`bodies.txt`、`table.md`）。

## 10. 执行记录（批次 1，2026-12-10）

分支 sync/recomp-0.22（基于 ohos-port），已合 23 个上游提交 + 3 个本地修正提交。
合并方式：git format-patch → 行尾归一（LF）→ 剔除本仓库没有的路径 → GNU patch -p1 -F3（三方 fuzz），每个提交保留原作者与提交说明，冲突逐个手工收敛。

### 已合（顺序即依赖顺序）

| 提交 | 说明 |
|---|---|
| 735e9f8 | gitignore 旁路构建目录（/build-*/ /obj-*/） |
| bdf0231 | 游戏代码 -O2（GENARCH 保留本仓库的 x86-64-v3，不采 SSE4.2） |
| b109b1b 2a411a9 | 攻击窗口起点/终点对齐 30fps：hle/atkstep.c，保留本仓库的 MHGU_ATKTRACE 互斥 |
| e2258fa | 阿克托尔尾扫转向按 step 缩放（gen.py PATCHES 0x103e0d0） |
| 9dd7909 207a7d5 | 水龙出水弧线、千刃龙母子投掷（hle/emjump.c） |
| 2737d52 | dummy 调试特性（hold/aim/scale） |
| 602aaf1 | 解释器栈帧异常日志（interp.c） |
| 1373663 | 弩炮俯仰按 30fps 缩放 + 鼠标瞄准（新 hle/ballista.c，gen.py PATCHES 0x4a1894） |
| 7d681a1 + 2011885 | 村内走路抖动 FixWalkCycle：配置/UI 取自 7d681a1，实现取 2011885（新 hle/walkcycle.c，内存内改，无 datafix 缓存层） |
| 55db2e9 | FSR：迟到 3D 留在场景（斩龙翼膜） |
| 119c95f | 4K HUD 纵向接缝 |
| 4447799 | FSR FP16 开关（MHGU_FSR_FP16=0） |
| 4d2afd1 | RADV 深度 pass 程序切换加屏障 |
| 1b3f414 | NVN 命令缓冲额外余量 + 峰值日志（cmd_ptr / g_cmd_ovf） |
| c797afe b7bdb71 | 金手指改同一字的告警与去重 |
| 170b42e | 菜单几何表更新（整文件取上游） |
| f8d96a1 9feec74 | DE 村任务加载修复、部分 mod 启动崩溃修复（dispatch/interp/villagehub） |
| 990f176 45caebe | 返回地址/栈指针检查日志（dispatch/cpu.h，RET_FROM） |

### 明确不取的部分

- docs/STATUS.md、FAQ.md、上游 README*.md：本仓库不带上游状态页（补丁里这些路径的 hunk 全部剔除）。
- android/android.mk：本仓库 Android 走 native/build_native.sh，该文件已不存在（按 modify/delete 处理为删除）。
- runtime/datafix.c/.h 与 services/fs.c 的 datafix 层：被 2011885 的内存内方案取代。
- 韩语语言段：本仓库只有 en/es/zh，不引入 ko。

### 冲突与修正（全部有据）

| 文件 | 冲突 | 处理 |
|---|---|---|
| .gitignore | 上游去掉 build-linux/android 显式行 | 两侧并集，保留本仓库的 OHOS 段 |
| Makefile | GENFLAGS -O1 → -O2 与 GENARCH 相邻 | 只取 -O2，GENARCH 保持 x86-64-v3 |
| runtime/hle/atkstep.c | 头部说明块 + 本仓库的 ATKTRACE 互斥行 | 说明块整段取上游，末尾两行保留本仓库语义 |
| runtime/hle/menuptr_table.h | 表体差异 | 整文件取上游（上游本次替换了旧行，属权威数据） |
| runtime/settings_panel.cpp | fuzz 把新行插到 FSR quality 参数表中间 | 手工移回 Graphics 段 FixKerning 之后 |
| runtime/settings_locale.h | 韩语条目被 fuzz 插到文件末尾 | 删除（不引入韩语） |
| runtime/services/fs.c | datafix 层在本仓库本就不存在 | 跳过该 hunk |

### 验证

| 项 | 结果 |
|---|---|
| make gen（main） | 313 chunk / 35 s 通过，PATCHES 断言全过 |
| 生成代码语法 | main_041.c、main_250.c（ballista/emturn patch 所在）clang -fsyntax-only 通过 |
| 改动源文件 | 20 个 .c/.cpp -fsyntax-only 通过（settings_panel.cpp 仅需 -DMHGU_VERSION） |
| 单元测试 | make test-cheats 通过（含新的重叠告警） |
| OHOS 交叉编译 | runtime 121/121、cpp 8/8、game 390/390，0 失败 |
| 链接 | libmhgucore.so 59.9 MB、libmhgugame.so 128.6 MB，0 undefined |
| HAP | build/mhgu/ohos-port/MHGU-Recomp-OHOS-unsigned.hap，md5 b39bb7d7ec288b6a6872a4163a836ad9 |
| 签名+装机 | hap-build/MHGU-OM-0.22sync1-signed.hap，md5 ffae3ae5c4e69153bc526725f2bfede5，hdc install 成功 |
| 运行时证据 | 设备 log 出现 [walkcycle] the village walk's root motion evened out (lco_3 motion 2, keys 103-109)；[stack] 0 条；已 present 4200 帧无崩溃 |

### 需要在游戏里人工确认

- 60/120 fps 下 Critical Juncture 反击、气刃大回旋收尾、阿克托尔尾扫、水龙出水、千刃龙投掷是否与 30 fps 一致（只保证代码与上游一致）。
- 斩龙翼膜在 FSR 3.1 下的成像；FSR 4 走 fsr4.c，本次 HUD 检测改动对两条路都生效，但需眼验。
- 弩炮瞄准（触屏/手柄双路径）。
- 村内走路观感（挂钩已确认触发）。

### 批次 1 之后的下一步（未做）

批次 2（平台层）：plat_written_pages（抄 platform/android.c 的 mprotect 引擎）、plat_lock_file、plat_list_dir、hle/limiter.c、SDL_ohosaudio 缓冲对齐。

## 11. 批次 2 执行记录（平台层：写跟踪 / 帧限速器 / 音频周期，2026-12-10）

### 做了什么

| 项 | 位置 | 说明 |
|---|---|---|
| 页写跟踪 | `runtime/platform/ohos.c` | 整套搬自 `runtime/platform/android.c`：16 KB 块，查询后置只读，写故障标记已写，热块退避、map_count 预算、空闲注销。渲染器本来就在调 `plat_written_pages()`（`nvn/vulkan/textures.c:534,553`），此前鸿蒙恒返回 -1 → 每帧整块哈希纹理/缓冲 |
| 故障处理 | `ohos.c` fault_handler | 写故障先 `wt_fault()`（必须在 `lazy_commit()` 之前，否则只读页无限故障），并保存/恢复 errno |
| 宿主写 | `ohos.c` plat_commit / plat_protect | `wt_disarm()` / `wt_forget()`：内核或 mprotect 调用者写之前先放开只读 |
| EFAULT 读 | `ohos.c` plat_pread | 内核写不进只读页：先解除、再 pread、短读继续；连续 EFAULT 走宿主缓冲中转 |
| pread 声明 | `runtime/platform.h`、`linux.c` | `plat_pread` 从「仅 `__ANDROID__`」改成全 POSIX 声明，`linux.c` 补直通实现（PC 无跟踪） |
| 帧限速器 | `runtime/hle/limiter.c`（上游 9ecf9ea 整文件）+ `main.c`/`mods.h` | 限速器睡到接近帧时间再自旋，省掉每帧 1–2 ms 空转；`MHGU_SLEEP_LIMITER=0` 回退，`MHGU_SLEEP_LIMITER_LOG=1` 打统计 |
| 音频周期 | `runtime/services/audio.c` | 鸿蒙也置 `SDL_AUDIO_DEVICE_SAMPLE_FRAMES=480`（10 ms）；`SDL_ohosaudio` 把 OHAudio 回调尺寸钉在 SDL sample frames 上，`pacing()` 再按设备周期算队列目标 |

### 设备实测（HUAWEI SGT-AL10）

```
[plat] page write tracking on: 16 KB blocks, up to 20265 read-only runs (vm.max_map_count 65530)
[audren] output stereo; device 48000 Hz, 2 channels, 480 frames/period; queue target 1200 samples
```

- 队列目标从 1024 帧时的 4096 样本（85 ms）降到 1200 样本（25 ms）。
- 1500 帧无 FATAL/SIGSEGV，进程存活。
- 关掉跟踪的手动开关：`env.txt` 里 `MHGU_NO_WRITE_WATCH=1`；统计：`MHGU_WT_STATS=1`（每 2 s 一行）。

### 没做（依赖或收益不足）

- `plat_lock_file` + 着色器缓存单写者（上游 5a4a8ca）：调用点在 `exec.c` 的程序缓存里（与 CACHE_FORMAT 2 一起改），归到批次 4。
- `plat_list_dir` + romfs 预扫描（上游 c0c33f2）：本仓库直读模式已有自己的 romfs 索引缓存（冷启 34 s、命中 3.9 s），收益只落在首次启动，风险在 `romfs.c`（与上游差 327 行）。

### 下一步

批次 3：12 个设置类提交一次改（死区、选设备、收刀/组合键、相机键、兼容模式开关、日志时间戳），一次重编 `config.c` + `config_store.c` + `settings_panel.cpp` + 两种语言表。

## 12. 批次 2/3 收尾与写时跟踪停用（2026-12-11）

### 现在这版实际生效的改动

| 项 | 状态 |
|---|---|
| 绝对回避方向随左摇杆 | 生效（2a7eac0 + ControlType 方向输入时把最终左摇杆镜像进右摇杆 40 ms） |
| 帧限速器 hle/limiter.c | 生效，实测 600 frames / 5.0 s，睡 5.73 ms，自旋 0.192 ms |
| 音频 480 帧周期 | 生效，480 frames/period；queue target 1200 samples（原 1024 帧 / 4096 样本） |
| 批次 3 设置项 | 生效：摇杆死区、Sheathe 动作、R+X+A 组合键、兼容模式、Menus 绑定联动 |
| 页写跟踪（mprotect） | 默认关闭（见下），MHGU_WRITE_WATCH_ON=1 可开 |

### 写时跟踪为什么关掉

探针（wt-probe.log）在标题 → 开场影片（movie06.mp4）这一段的记录：

```
[hb] … 5904 wt queries, 716 armed, 39 faults …
[wt] fault handled at 10463ac200 (block 71915)
… 16 KB 一块，块 71915 起连成一片（guest +1.18 GB）…
（日志到此为止：没有 NESTED fault、没有 UNRESOLVED、没有 [fault]/[exit] 报告）
```

排除法：不是死在我们的信号处理器里（嵌套故障探针没触发），不是缺页兜不住（UNRESOLVED 没出现），也不是渲染器报错退出（没有 [fault]）。进程是被外部直接收掉的——只剩三类可能：写故障风暴把线程拖死被系统判死、mprotect 分裂导致的 VMA 抖动、或影片路径与 guest 内存的竞态。

这条路径只在影片/大块 guest 写入时踩到，先默认关掉、保留实现，等单独一轮调查（见下）。

### 两次打包事故（都已堵住）

| 事故 | 现象 | 根因 | 防护 |
|---|---|---|---|
| 缺对象 | probe=-1、gamepad=-1、core_start 不跑 | 编译失败会删掉 .o，脚本没补回，runtime_actions.o 整块丢失 | 链接前按源文件补齐所有对象 |
| 宏飞出作用域 | 同上，hilog：symbol not found … s=PUT | if (p->sprint_sheathe) PUT(...) 被 fuzz 插进 act_save()，而 PUT 是 act_format() 的局部宏；stub 用 RTLD_NOW 打开 core，一个符号缺失整个 .so 拒绝加载 | 链接后把 undefined 符号与基线逐条比对，多一条就构建失败 |

两条都写进 /root/build/mhgu-ohos/rebuild-safe.sh：缺对象自动补编 + undefined beyond good core 必须为 0。

### 下一轮写时跟踪调查（不需要用户跑）

1. wt_spin / wt_open / wt_unprotect 改成有界等待：超过约 500 ms 就把块强制置 DIRTY 并记一行（信号安全写），把卡死从静默变成证据。
2. 影片路径加探针：hle/movie.c 的帧拷贝前后各一行（plat_probe_line），确认死在拷贝中还是拷贝后。
3. 看门狗线程：主线程 3 s 没有心跳就记一行（区分卡死被杀和瞬间消失）。
4. 若确认是故障风暴：把 wt_arm 的布防粒度从 16 KB 提到 64 KB（与 chunk 对齐，少 4 倍故障与 VMA 分裂），或对影片这类大块写入区域做白名单直接不布防。

### 补充（2026-12-11 第二次静默死亡）

写时跟踪重新启用后又死了第二次：跑了 12600 帧 / 413 s，在中枢菜单里，日志最后一行是 `[fs] mounted host directory …/Saves`，没有任何故障报告、没有 `[fault]`、没有 `[exit]`。

结论：这套 mprotect 写跟踪在 Maleoon 935 + MUSL 这套组合上还站不住，而且不是“再修一个点”的问题（两次都是无声死亡，位置不固定：影片、存档挂载后）。

处置：
- 新增 `[Graphics] NoWriteWatch`（默认 On = 跟踪关闭，渲染器哈希内容），设置 → 图形 里可切换；
  `MHGU_WRITE_WATCH_ON=1` / `MHGU_NO_WRITE_WATCH` 仍可覆盖，供以后复现；
- 影片让路机制（`movie_video_active` + `wt_suspend_all`）保留，修好跟踪后直接可用；
- 待办（跟踪复活时要一起看）：`fs.c` 的 `config_dirty.txt` 每次提交都追加一行，长期使用会无限增长。

如果想帮复现：设置 → 图形 → 关掉 “No page write tracking”，玩到崩，把 `mhgu-log.txt` 发我（现在每行有时间戳）。


## 13. 构建闸门教训：改源码后必须重新 rsync（2026-12-11）

连续多次"改了没生效"的根因：rebuild-safe.sh 第 12 行 `rsync -a $WS/MHGU-Relink/runtime/ $B/runtime/` 只在跑脚本时同步一次。若改了仓库源码后**没有重跑 rebuild-safe.sh**，或在它之后又改了源码就直接 stage-libs + build_hap_fast，构建树 /root/build/relink/runtime/ 仍是旧源码，编出的 .o 和 libmhgucore.so 全是旧的——HAP 看着是新的（时间戳/md5 变），里面跑的还是老逻辑。

铁证：诊断版日志里仍有已删除的 [ART-DIAG]；查时间戳发现仓库 touch.cpp 13:21、同步树 touch.cpp 13:04（旧）、runtime_touch.o 13:05。上次同类事故见 0771e61。

**强制流程（每次改 runtime 源码后）**：
1. 先 `rsync -a $WS/MHGU-Relink/runtime/ /root/build/relink/runtime/`（或确保重跑 rebuild-safe.sh 且在它之后再无源码改动）；
2. `bash /root/build/mhgu-ohos/rebuild-safe.sh`；
3. **验证特征值**：`stat` 对比同步树源码与仓库 mtime 一致；对象 .o mtime > 源码；`strings -a libmhgucore.so | grep <本次改动的特征串>` 必须命中/消失；
4. stage-libs → build_hap_fast → 签名 → install；
5. 装机后**抓设备日志验证特征**（如 ART-DIAG 应为 0），再让用户测。绝不在没验证特征前让用户反复试。

另：hdc.exe 是 Windows 程序，install -r / file recv 的**本地路径必须给 Windows 路径**（D:\...），给 /mnt/d/... 会拼出 D:\...\/mnt/d/... 而报 no such file。file recv 远端路径用 /data/app/el2/100/base/com.mhgu.relink.ohos/haps/entry/files/mhgu.log（日志名是 mhgu.log，不是 log.txt）。


## 14. 扳机键 ZL/ZR 松手卡死根因与修复（2026-12-11）

现象：LT/RT 第一次 engage 后永远不 release（日志 20 秒无 release），ZL/ZR 卡死。

查证（NX2Harmony 权威参考 backends/KSA/native-harmonyos/ohos/frontend_gamepad_ohos.c + 鸿蒙 GameControllerKit 官方文档）：
- 鸿蒙官方手柄走 GameControllerKit（\`libohgame_controller.z.so\`），扳机**同时注册 ButtonInputMonitor（数字 DOWN/UP）和 AxisInputMonitor（模拟值）**。
- 我们的 \`ohos/native-bridge/ohos_gamepad.cpp\` 已经是同款 NX2 风格：cb_zl/cb_zr 数字监听写 SDL 虚拟轴 4/5（DOWN=32767/UP=0），on_axis 的 trigger 分支也写同一根轴。
- **根因**：两个源写同一虚拟轴打架——数字 UP 写 0 后，轴监听把松手后仍卡在 32767 的模拟值写回来，覆盖 0，于是 host_input 读到的一直是 32767，lt_held 永远释放不了。
- **修复**：加 g_zl_digital/g_zr_digital 标记——一旦该扳机收到过数字按钮事件，轴监听就不再写该虚拟轴；数字按钮全权负责按下/松开。没有数字监听的手柄仍走轴（兼容）。

构建注意：ohos_gamepad.cpp 的构建副本在 \`/root/build/mhgu-ohos/ohos_gamepad.cpp\`（不是仓库），需先 cp 同步再用 \`rebuild_panel.sh\` 里的 clang++ 命令单独编 \`ohos_gamepad.o\`，然后 relink_core_sync.sh → stage_split2.sh → build_hap_fast.sh。原 .o 是 12-10 的旧文件，rebuild-safe.sh 不管它。

教训：SDL3 3.4.18 没有 OHOS joystick 后端，手柄靠 native-bridge 的 GameControllerKit 实现，不在 runtime/ 里，rebuild-safe.sh 的 rsync 不会碰它。改手柄逻辑必须走 rebuild_panel.sh 那条链。
