# Xth 0.2.5 简易触控（simple_touch）与 config 字段逆向报告

- 分析人：xth-simple（子任务）
- 日期：2026-07-30
- 二进制：`build/mhgu/xth025/lib/arm64-v8a/libmain.so`（aarch64 Android Bionic，本地符号未 strip）
- 工具：OHOS SDK llvm-nm / llvm-objdump / llvm-readelf（绝对路径）
- 纪律：只分析 + 只写本报告；未改 `/root/build/relink` 下任何代码。不确定处标「未验证」。

---

## 1. simple_touch_mode 完整逻辑

### 1.1 证据（llvm-objdump -d --start-address=0x15261b8 --stop-address=0x15262b0）

函数符号：`_ZN12_GLOBAL__N_117simple_touch_modeERKNS_5StateE`（t，0x15261b8，实际函数体 0xE0 字节到 0x1526294；任务给的 0x100 是上界估计）。

关键反汇编（节选，地址:指令）：

```
15261c4: adrp x8, 0x4855000 ; ldr w8, [x8,#2784]   -> 读 State 单例 0x4855000 + 0xAE0 的 32-bit 布局枚举
15261cc: cmp w8,#4  ; b.eq -> mode=0
15261d4: cmp w8,#6  ; b.eq -> mode=1
15261dc: cmp w8,#10 ; b.ne -> 检查 15
15261e4: mov w19,#2                                -> mode=2
1526214: cmp w8,#15 ; csinv w19,#3,wzr,eq           -> mode=3（enum==15），否则 -1
1526228: adrp x8,0x4855000 ; ldrb w8,[x8,#2809]     -> byte 0x4855AF1，为 0 直接返回 -1
1526234: adrp x8,0x4828000 ; add x8,x8,#2176        -> 0x4828880 的 32-bit 武器/状态值
1526240: cmp w9,#1 ; ccmp w19,#3,#4,ne ; b.ne       -> 要求该值==1 且 mode==3，否则 -1
1526254: ldrb w9,[x8,#0xD278] ; cbnz -> -1
1526264: ldrb w8,[x8,#0xD27A] ; cbnz -> -1
152626c: bl overlay_menu_open ; tbz w0,#0 -> 继续；打开菜单时返回 -1
152627c: mov w0,w19 ; bl config_live_simple_touch_enabled@plt
1526284: cmp w0,#0 ; csinv w0,w19,wzr,ne            -> enabled!=0 返回 mode，否则返回 -1
```

### 1.2 C 风格伪代码

```c
// 返回 >=0：简易触控模式号（0..3）；-1：不启用简易触控（走常规布局）
int simple_touch_mode(const State &st) {
    // State 单例基址 0x4855000，布局枚举在 +0xAE0（=0x4855AE0）
    uint32_t layout = *(uint32_t *)(0x4855000 + 0xAE0);
    int mode;
    switch (layout) {
        case 4:  mode = 0; break;   // 推断：SimpleHeavy（重弩）——见 1.4
        case 6:  mode = 1; break;   // 推断：SimpleLight（轻弩）
        case 10: mode = 2; break;   // 推断：SimpleBow（弓）
        case 15: mode = 3; break;   // 推断：SimpleProwlerRanged（猎猫远程）
        default: return -1;
    }
    // 全局开关位（0x4855AF1）；关则任何简易触控都不生效
    if (!*(uint8_t *)(0x4855000 + 0xAF1)) return -1;
    // 额外门控：另一全局（0x4828880）值==1 且 mode==3，且两个标志字节为 0
    if (*(uint32_t *)0x4828880 != 1 || mode != 3) return -1;
    if (*(uint8_t *)(0x4828880 + 0xD278)) return -1;
    if (*(uint8_t *)(0x4828880 + 0xD27A)) return -1;
    if (overlay_menu_open()) return -1;
    // 每种模式独立的用户开关（4 元素原子数组）
    return config_live_simple_touch_enabled(mode) ? mode : -1;
}
```

### 1.3 返回值怎样决定行为（调用点证据）

- `0x1520ad8` 调 simple_touch_mode：`cmp w0, [x21,#136]`（State 里缓存的当前简易模式），不同则走重算/切换路径；`0x1520e20` 再调：`tbnz w0,#31` 跳 0x152123c（把 state 字段设为 5，即回到常规触控状态），否则 `str w0,[x21,#136]` 保存模式。
- `touch_input` 中 `0x1529680-0x15296f4` 重复同一判定，并把结果与 `[x9,#2796]` 比较，不同则清掉触点缓存（`0x4855000+0xAE3` 起 8 字节和 4 字节字段），即模式变化时重置触摸状态。
- `0x152ba64-0x152baa0` 判定后若开启，`orr x20,x20,#0x80` / `orr x8,x8,#0x80` 给状态位打 0x80 标记。
- 结论：**返回 -1 = 禁用简易触控，回到常规虚拟按键布局；返回 0..3 = 进入对应远程武器的简易触控布局并缓存到 state**。状态切换时会清除旧触点，避免跨布局残留。

### 1.4 4/6/10/15 的布局类型与用户可见描述

- 严格证据：反汇编只能确认 enum 值到 mode 0..3 的映射；**enum 值 4/6/10/15 对应的武器名属于推断（未完全验证）**。
- 推断依据：`config_live_simple_touch_enabled(idx)` 访问的是 4 元素数组，而默认 ini 恰有 4 组键 `SimpleHeavy / SimpleLight / SimpleBow / SimpleProwlerRanged`（见 2.2）；二进制 strings 有说明：
  - `Configure simple touch gestures separately for each ranged weapon type.`（文件偏移 0x22B18F）
  - `With a bow or a bowgun in hand, in a hunt, the touch controls change to a layout of their own. Its buttons are moved in the editor.`
  - 因此最自然的对应是：Heavy=重弩、Light=轻弩、Bow=弓、ProwlerRanged=猎猫远程。
- 用户可见描述（来自二进制英文字符串，权威 changelog 中未见 0.2.5 对应条目）：
  > 手持弓/弩时任务内自动切换到独立的简易触控布局，按钮位置可在编辑器中移动；每种远程武器可单独开关，并可分别设置手势延迟（Delay）和滑动距离（Distance）。
- 注意区分：strings 中另有 `Simple: one button for what goes together...` 是**菜单/按键映射**的 Simple/Advanced 概念，与本节触控简易布局无关。
- 提供的 `changelog.zh.txt` 是 0.2.3（2026-11-15）内容，逐行检查未出现 0.2.5 简易触控条目；**该 changelog 不能作为本功能中文描述的依据（未验证）**。

---

## 2. config 字段反汇编与 ini 键/默认值

### 2.1 accessor 反汇编结论

| accessor | 地址 | 行为 |
| --- | --- | --- |
| config_live_simple_touch_enabled(int idx) | 0x12EC130 | idx>3 返回 0；否则 `SDL_GetAtomicInt(live_simple_touch_enabled[4] + idx*4)`，符号 `live_simple_touch_enabled` = 0x2F63FD8（.bss，冷启动全 0） |
| config_live_simple_touch_delay(int idx) | 0x12EC150 | idx>3 返回 30；否则读 `live_simple_touch_delay[4]` = 0x1CD9360（.data，4 个 int 均为 30） |
| config_live_simple_touch_distance(int idx) | 0x12EC170 | idx>3 返回 2；否则读 `live_simple_touch_distance[4]` = 0x1CD9370（.data，4 个 int 均为 2） |
| config_live_touch_combo_simultaneous(void) | 0x12EBAC0 | 读 `preset_behavior_active`(0x2F6246C)：0 → 取 `live_touch_combo_simultaneous`(0x2F63A18)；非0 → 取 `preset_simultaneous`(0x2F639FC) |

data 段复核（llvm-readelf：.data VA 0x1CD56E8 / off 0x1CCD6E8，delta 0x8000；按正确文件偏移读）：
```
0x1cd9360=30  0x1cd9364=30  0x1cd9368=30  0x1cd936c=30
0x1cd9370=2   0x1cd9374=2   0x1cd9378=2   0x1cd937c=2
```
.bss（0x2EDD400 起）符号复核：`live_simple_touch_enabled`=0x2F63FD8、`live_touch_combo_simultaneous`=0x2F63A18、`preset_simultaneous`=0x2F639FC、`preset_behavior_active`=0x2F6246C，均零初始化。
combo_simultaneous 的 preset/live 双轨与 `config_live_touch_button_camera`（0x12EBB28）完全同构；`config_set_touch_preset_behavior`（0x12EB9AC）批量写 preset_*。

引用点：
- delay：`0x151E594`、`0x151E91C`（adaptive_resolve 附近）、`0x152A9B0`（touch_input）。
- distance：`0x151E594`、`0x151E91C`。
- enabled：`0x1526280`（simple_touch_mode）、`0x15296EC` / `0x152BA9C`（touch_input）。
- combo_simultaneous：`0x151FE60`（touch_event）→ 决定按键组合是「同时按下」还是「有序前缀」，`cset w8,ne` 写入 state+0x20，`ordered_combo_prefix` 写入 state+0x90。
- 补充：`publish_live`（0x12E9588）0x12EA010-0x12EA09C 用 4 次循环把 Config 结构偏移 `7312/7328/7344` 分别写入 `live_simple_touch_enabled`(0x2F63FD8)、`live_simple_touch_delay`(0x1CD9360)、`live_simple_touch_distance`(0x1CD9370)，与 ini 的 4 个 Simple* 键一一对应。

### 2.2 ini section/key 与默认值

默认 ini 模板位于 .rodata，`[Touch]` 段起始文件偏移 0x30CF95，片段（0x30D280 附近）：
```
; Default: Off
ComboSimultaneous = On
AutoR = Off
; Touch drag mode: SlideCombo, HoldCombo, or CameraDrag.
ButtonCamera = AdaptiveCombo
SimpleHeavy = Off
SimpleLight = Off
SimpleBow = Off
SimpleProwlerRanged = Off
SimpleHeavyDelay = 30
SimpleLightDelay = 30
SimpleBowDelay = 30
SimpleProwlerRangedDelay = 30
SimpleHeavyDistance = 2
SimpleLightDistance = 2
SimpleBowDistance = 2
SimpleProwlerRangedDistance = 2
```
注意：模板注释写 `Default: Off`（指 AutoR 的注释），但 `ComboSimultaneous = On` 是模板实际写入值。补充证据：`publish_live`（0x12E9588）在 0x12E9F8C 从配置结构的 `+7360` 写入 `live_touch_combo_simultaneous`(0x2F63A18)，说明 ini 值会发布到 live 原子；冷启动 .bss 初始为 0。默认 ini 模板给出 On；**纯冷启动（无 ini/配置结构未填该位）为 Off**（加载链路的默认配置结构来源未逐指令追溯，标为未验证）。

### 2.3 字段表

| 字段 | ini section/key（4 模式） | 类型 | 二进制默认 | 合理范围 | 说明 |
| --- | --- | --- | --- | --- | --- |
| simple_touch_enabled[4] | [Touch] SimpleHeavy / SimpleLight / SimpleBow / SimpleProwlerRanged | bool（原子 int） | Off / Off / Off / Off（.bss=0） | 0/1 | 每种远程武器独立开关 |
| simple_touch_delay[4] | [Touch] SimpleHeavyDelay / SimpleLightDelay / SimpleBowDelay / SimpleProwlerRangedDelay | int | 30 / 30 / 30 / 30 | 建议 0..500（ms，未验证上限） | 手势触发延迟；accessor 越界回退 30 |
| simple_touch_distance[4] | [Touch] SimpleHeavyDistance / SimpleLightDistance / SimpleBowDistance / SimpleProwlerRangedDistance | int | 2 / 2 / 2 / 2 | 建议 0..100（距离阈值单位未验证） | 滑动距离阈值；accessor 越界回退 2 |
| touch_combo_simultaneous | [Touch] ComboSimultaneous | bool（原子 int） | ini 模板 On；冷启动 .bss=0 | 0/1 | 组合键同时按下；与 preset 双轨 |

---

## 3. 移植到 relink 的精确插入位置与代码模板

> 以下仅为模板，**未写入** `/root/build/relink`。

### 3.1 runtime/config.h

(a) Config 结构：在 `touch_hud`（第 174 行）之后插入（紧邻其他 [Touch] 字段）：
```c
    int simple_touch_enabled[4];   // [Touch] Simple*：简易触控开关，0/1，index=mode(0..3)
    int simple_touch_delay[4];     // [Touch] Simple*Delay：手势延迟，默认 30
    int simple_touch_distance[4];  // [Touch] Simple*Distance：手势距离，默认 2
    int touch_combo_simultaneous;  // [Touch] ComboSimultaneous：0 有序组合，1 同时按下
```
(b) 常量：可在 `TOUCH_WEAPON_LAYOUTS`（第 50 行）附近加 `#define SIMPLE_TOUCH_MODES 4`。
(c) accessor 声明：在第 399 行 `config_live_touch_auto_r` 后插入：
```c
int config_live_simple_touch_enabled(int mode);    // mode 0..3；越界返回 0
int config_live_simple_touch_delay(int mode);      // 越界返回 30
int config_live_simple_touch_distance(int mode);   // 越界返回 2
int config_live_touch_combo_simultaneous(void);    // [Touch] ComboSimultaneous
```

### 3.2 runtime/config.c

(a) `CONFIG_DEFAULT_VALUES`：在第 141 行 `.touch_auto_r = 0` 附近插入：
```c
    .simple_touch_enabled = {0, 0, 0, 0},                       \
    .simple_touch_delay = {30, 30, 30, 30},                     \
    .simple_touch_distance = {2, 2, 2, 2},                      \
    .touch_combo_simultaneous = 1,                              \
```
（`touch_combo_simultaneous = 1` 对应 Xth 默认 ini 的 On；如需严格匹配冷启动可设 0，建议以 ini 模板为准。）

(b) `g_settings`：在第 1231-1232 行 `ON_OFF("Touch", "AutoR"...)` 后插入：
```c
    ON_OFF("Touch", "SimpleHeavy", simple_touch_enabled[0], false),
    ON_OFF("Touch", "SimpleLight", simple_touch_enabled[1], false),
    ON_OFF("Touch", "SimpleBow", simple_touch_enabled[2], false),
    ON_OFF("Touch", "SimpleProwlerRanged", simple_touch_enabled[3], false),
    ON_OFF("Touch", "ComboSimultaneous", touch_combo_simultaneous, false),
    {"Touch", "SimpleHeavyDelay", SET_INT, F(simple_touch_delay[0]), 0, 0, 500, NULL, NULL, false, ERR_MISC},
    {"Touch", "SimpleLightDelay", SET_INT, F(simple_touch_delay[1]), 0, 0, 500, NULL, NULL, false, ERR_MISC},
    {"Touch", "SimpleBowDelay", SET_INT, F(simple_touch_delay[2]), 0, 0, 500, NULL, NULL, false, ERR_MISC},
    {"Touch", "SimpleProwlerRangedDelay", SET_INT, F(simple_touch_delay[3]), 0, 0, 500, NULL, NULL, false, ERR_MISC},
    {"Touch", "SimpleHeavyDistance", SET_INT, F(simple_touch_distance[0]), 0, 0, 100, NULL, NULL, false, ERR_MISC},
    {"Touch", "SimpleLightDistance", SET_INT, F(simple_touch_distance[1]), 0, 0, 100, NULL, NULL, false, ERR_MISC},
    {"Touch", "SimpleBowDistance", SET_INT, F(simple_touch_distance[2]), 0, 0, 100, NULL, NULL, false, ERR_MISC},
    {"Touch", "SimpleProwlerRangedDistance", SET_INT, F(simple_touch_distance[3]), 0, 0, 100, NULL, NULL, false, ERR_MISC},
```
（`ON_OFF` 宏在 1140 行，`F` 宏在 1139 行；范围 0..500 / 0..100 为建议值，二进制未暴露上限校验。）

### 3.3 runtime/config_store.c

(a) 原子变量：第 21 行附近新增：
```c
static SDL_AtomicInt live_simple_touch_enabled[SIMPLE_TOUCH_MODES];
static SDL_AtomicInt live_simple_touch_delay[SIMPLE_TOUCH_MODES] = {{30},{30},{30},{30}};
static SDL_AtomicInt live_simple_touch_distance[SIMPLE_TOUCH_MODES] = {{2},{2},{2},{2}};
static SDL_AtomicInt live_touch_combo_simultaneous = {1};
```
(b) `publish_live`：第 129 行（`live_touch_floating` 之后）插入：
```c
    for (int i = 0; i < SIMPLE_TOUCH_MODES; i++) {
        if (all || c->simple_touch_enabled[i] != saved.simple_touch_enabled[i])
            SDL_SetAtomicInt(&live_simple_touch_enabled[i], c->simple_touch_enabled[i]);
        if (all || c->simple_touch_delay[i] != saved.simple_touch_delay[i])
            SDL_SetAtomicInt(&live_simple_touch_delay[i], c->simple_touch_delay[i]);
        if (all || c->simple_touch_distance[i] != saved.simple_touch_distance[i])
            SDL_SetAtomicInt(&live_simple_touch_distance[i], c->simple_touch_distance[i]);
    }
    if (all || c->touch_combo_simultaneous != saved.touch_combo_simultaneous)
        SDL_SetAtomicInt(&live_touch_combo_simultaneous, c->touch_combo_simultaneous);
```
(c) accessor 实现：第 328 行（`config_live_touch_floating` 后）插入：
```c
int config_live_simple_touch_enabled(int mode) {
    return mode >= 0 && mode < SIMPLE_TOUCH_MODES ? SDL_GetAtomicInt(&live_simple_touch_enabled[mode]) : 0;
}
int config_live_simple_touch_delay(int mode) {
    return mode >= 0 && mode < SIMPLE_TOUCH_MODES ? SDL_GetAtomicInt(&live_simple_touch_delay[mode]) : 30;
}
int config_live_simple_touch_distance(int mode) {
    return mode >= 0 && mode < SIMPLE_TOUCH_MODES ? SDL_GetAtomicInt(&live_simple_touch_distance[mode]) : 2;
}
int config_live_touch_combo_simultaneous(void) { return SDL_GetAtomicInt(&live_touch_combo_simultaneous); }
```

### 3.4 runtime/settings_panel.cpp（UI 建议，不写码）

- `same_config` 的 SAME 宏区（第 627-652 行）增补 4 个数组字段的 memcmp 与 combo_simultaneous 的 SAME。
- 草稿合并区（第 2269-2282 行）同步拷贝新字段。
- `touch_rows()`（第 2960 行起）在 `touch.auto_r`（2969 行）后加 UI：
  - 一行子页入口 `touch.simple`（名称如「简易触控（远程武器）」），子页里 4 组开关 + Delay/Distance 数字输入；
  - 一行 `touch.combo_simultaneous`（「组合键同时按下」，bool，help 用 ini("ComboSimultaneous")）。
- 只需改 config.h / config.c / config_store.c / settings_panel.cpp；`touch.cpp` 消费侧由主任务集成。

---

## 4. 移植清单（交接用）

| 项 | 值 | 落点 |
| --- | --- | --- |
| 简易触控模式数 | 4（mode 0..3） | config.h SIMPLE_TOUCH_MODES |
| enabled | [Touch] SimpleHeavy/Light/Bow/ProwlerRanged，默认 Off | Config + g_settings + live 原子 + accessor |
| delay | 同名 + Delay，默认 30 int，建议 0..500 | 同上；越界回退 30 |
| distance | 同名 + Distance，默认 2 int，建议 0..100 | 同上；越界回退 2 |
| combo_simultaneous | [Touch] ComboSimultaneous，默认 On | Config + g_settings + live 原子 + accessor |
| 运行时接入 | simple_touch_mode() 返回 -1 走常规布局，0..3 走简易布局并缓存 state；切换清触点 | runtime/touch.cpp（主任务） |

### 未验证项
1. enum 4/6/10/15 → 重弩/轻弩/弓/猎猫 的武器名对应（由 ini 键与 strings 推断，未找到直接枚举字符串）。
2. delay/distance 的单位与合法上限（二进制无校验指令证据；范围仅为建议）。
3. `0x4828880` 全局值的语义及其 +0xD278/+0xD27A 两个标志字节（判定为 mode 3 专属门控，含义未验证）。
4. 冷启动（无 ini）时 combo_simultaneous 是否严格为 Off（.bss=0 与 ini 模板 On 冲突，加载链路赋值点未定位到具体指令）。
5. 提供的 changelog.zh.txt 为 0.2.3，无 0.2.5 简易触控中文条目；中文用户文案需另定。

### 证据索引
- 反汇编：`llvm-objdump -d --start-address=0x15261b8 --stop-address=0x15262b0`（simple_touch_mode）、`--start-address=0x12ec130 --stop-address=0x12ec190`（三个 simple accessor）、`--start-address=0x12ebac0 --stop-address=0x12ebaf4`（combo_simultaneous）。
- 符号：`llvm-nm -n` 复核 live_simple_touch_delay=0x1CD9360 / distance=0x1CD9370 / enabled=0x2F63FD8 / live_touch_combo_simultaneous=0x2F63A18 / preset_simultaneous=0x2F639FC / preset_behavior_active=0x2F6246C。
- ini 模板：.rodata 文件偏移 0x30D240-0x30D400；`[Touch]` 段头 0x30CF95。
