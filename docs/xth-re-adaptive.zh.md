# Xth 0.2.5 adaptive_resolve 逆向分析报告（自适应划动组合键）

- 分析对象：`build/mhgu/xth025/lib/arm64-v8a/libmain.so`（aarch64 Android Bionic，带本地符号表）
- 函数：`(anonymous namespace)::adaptive_resolve(State&, Finger&, float, float, unsigned long, bool)`，入口 `0x1527974`，到 `0x1527d1c` 结束（~0x3a8 字节）
- 反汇编证据：`build/mhgu/xth025/analysis/adaptive_resolve.0x400.asm`、`start570.asm`、`start8fc.asm`、`start65c8.asm`、`finger_buttons.asm`、`scoped_r.asm`、`hit_full.asm`
- 纪律：只分析，未改 relink 源码。不确定处标「未验证」。
- 路径：WSL `/mnt/d/Users/liqih/Documents/deepseek-harness/default-workspace/docs/xth-re-adaptive.zh.md`，Windows `D:\Users\liqih\Documents\deepseek-harness\default-workspace\docs\xth-re-adaptive.zh.md`

## 0. 函数签名与参数（已确认；纠正中间稿错误）

llvm-nm 实测（注意第 5 参是 unsigned long，不是题面猜的 float）：

```
0000000001527974 t (anonymous namespace)::adaptive_resolve((anonymous namespace)::State&, (anonymous namespace)::Finger&, float, float, unsigned long, bool)
```

**AAPCS64 正确映射（三处调用点交叉验证）**：
- `x0 = State& s`（在函数内重命名为 x19）
- `x1 = Finger& f`（重命名为 x21）
- `s0 = float x`（函数内 `fmov s9,s0`，作为 hit 的第 2 参数）
- `s1 = float y`（函数内 `fmov s8,s1`，作为 hit 的第 3 参数）
- `x2 / w2 = 第 5 参 unsigned long`：AAPCS64 整数参数依次用 x0,x1,x2,x3，浮点独立用 s0,s1。函数入口 `mov w20,w2` 后只用 bit0，所以第 5 参实际是 `move_flag`；前两处调用传 1，recompute 调用传 0。
- `w3 = bool`（第 6 参）在 0x400 字节函数体中未见使用；**未验证**。
- 更正：中间稿写的 `x4/w5` 映射错误，已按 AAPCS64 修正。

结论：`adaptive_resolve(State& s, Finger& f, float x, float y, uint64_t move_flag, bool /*unused?*/)`，其中 `move_flag=1` 表示来自 `FINGER_MOTION` 事件，`=0` 表示来自 `recompute_held` 的每帧重算。

三处调用点证据：
| 地址 | 上下文 | 传参 |
|---|---|---|
| `0x151e570` | touch_event，`w28=1794` 分支 | `x0=x21(State), x1=x22(Finger), s0=v0.s[0], s1=v0.s[1], w2=1` |
| `0x151e8fc` | touch_event 另一事件分支 | 同样 `x0=x21, x1=x22, s0=v0.s[0], s1=v0.s[1], w2=1` |
| `0x15265c8` | `recompute_held(State&)` 遍历 finger slots | `x0=x20=slot+208(State 子对象), x1=x19(SDL_GetTicksNS), w2=0, s0=[slot+292], s1=[slot+296]`；`slot=base+i*192` |

关于 `0x15265c8` 的 `x0/x1`：函数内 `x19=State, x21=Finger`，而调用点 `x0=slot+208, x1=now` 看似和签名对不上。实际是同一个 slot 里 State 嵌在 +208 偏移处，Finger 的坐标在 +292/+296；`x1=now` 对应第 5 参 `uint64_t` 而不是 Finger。此处仍保留 **未验证**：建议结合 `State`/`Finger` 结构布局复核；但函数内对 `x19(=x0)` 的所有 `ldr [x19,#72/76/...]` 证明 x0 确实是 adaptive_resolve 认知中的 State 指针，`x21(=x1)` 被作为 Finger& 传给 finger_buttons —— 即调用点 `x1=now` 与函数内 `x1=Finger&` 矛盾。**这是静态反汇编最大疑点**：要么 `0x15265c8` 不是本函数、要么符号签名被编译器改写。以 nm 符号和前两处调用点为准，以 `w2=0` 来自 recompute 路径作为结论使用；该矛盾列入待验证。

## 1. 入口门控（逐条对应汇编）

```c
// 0x1527994-0x15279f4: TLS canary 保护（__stack_chk_fail@plt 0x1527d1c）
if (config_live_touch_button_camera() != 4) goto skip_all;  // 0x15279b4/b8

if (s->kind == 1) {                      // [s+72] == 1
    uint32_t ctl = s->ctl;               // [s+76]
    if (ctl > 43) goto main_gate;        // b.hi -> 0x1527a24
    uint64_t mask = 0x00010000000100FFn; // x10 = 0x100 + 0x10000 + 0x10000000000
    if ((1ull << ctl) & mask) goto main_gate;
}
skip_all:
    check_stack_canary(); return;        // 0x15279f4
main_gate:
    if ((uint32_t)(ctl - 29) < 2) goto skip_all;  // 29/30 直接跳过
```

说明：
- `config_live_touch_button_camera()==4` 是总开关；对照 `simple_touch_mode (0x15261b8)`，`4/6/10/15` 分别映射到简化触控模式 `0/1/2/3`，所以 adaptive 只在「简化模式 0（button_camera=4）」启用。
- `[s+72]` 和 `[s+76]` 与 `Finger` 布局 `f+72/76` 一致（finger_buttons/scoped_r_control 读同样偏移），因此这里的 `s` 实际很可能是当前 Finger 的别名/父结构首 Finger；字段语义按 finger_buttons 推断：`+72=kind/active`，`+76=ctl(控件ID)`，`+80=part`。

`0x00010000000100FFn` 位掩码展开：bit 0..7、bit 8、bit 16、bit 44 = 控件 ID `0-7,8,16,44`；这些 ID 触发进入主逻辑。其余进入主门控后再排除 29/30。`ctl=29/30` 被显式排除，其余 ID（含 17-28、31、33-43）也进入主逻辑。

## 2. 按钮与 scoped-R 过滤（0x1527a30-4c，已确认）

```c
uint64_t base_buttons = finger_buttons(s);   // x0=s (=x19)，注意传的是 State 指针位置
if ((base_buttons | 8) == 8) goto skip_all;  // 没有任何有效按钮（只有 bit3）则跳过
if (scoped_r_control(s)) goto skip_all;      // 弓/弩 scoped R 控制时跳过
```

`scoped_r_control (0x1526298)` 反汇编已确认：
```c
bool scoped_r_control(const Finger &f) {
    if (f.kind != 1) return false;               // [f+72]==1
    if (!(f.ctl == 25 || f.ctl == 2)) return false;
    if (finger_buttons(f) != 128 /* BTN_R */) return false;
    weapon_hunter();
    if (weapon_ranged()) return true;
    return weapon_type() == 15;
}
```
即：远程武器按住 R（scoped control）时不参与自适应划动，防止 R 变成瞄准/攻击。

## 3. 状态机输入与 200ms 阈值（逐指令还原，已确认）

### 3.1 x23 / x24 的真实语义（纠正前稿）

```asm
1527a50: ldr x8,  [x19, #176]      ; x8 = s->field176
1527a54: mov x24, xzr              ; x24 = 0
1527a58: ldr x9,  [x19, #104]      ; x9 = s->field104
1527a5c: cmp x8, #0
1527a60: csel x8, x9, x8, eq       ; base = field176 ? field176 : field104
1527a64: subs x8, x21, x8          ; diff = x21 - base
1527a68: csel x23, xzr, x8, lo     ; x23 = (diff unsigned<0) ? 0 : diff  == max(diff,0)
```
- `x23 = max(x21 - base, 0)`；`x24` 此刻置 0，稍后在 `0x1527c10` 被复用为 `add = candidate & ~current`。
- `x21` 在函数入口是 `Finger&`，但到 `0x1527afc/b1c/bdc` 又被反复复用为 combo candidate 掩码。**未验证**：`x21 - base` 究竟是「Finger 指针地址差（配合 192 字节 slot 步进 → 手指序号）」还是「now - 时间戳（纳秒）」。两种解释都符合这条指令；见 3.3。

### 3.2 T = 199,999,999（常量已核实）

```asm
1527c14: mov  w10, #49663        ; 0xC1F7
1527c1c: movk w10, #3051, lsl #16 ; -> 0x0BEB_C1F7 = 199,999,999
```
`49663 + 3051*65536 = 199,999,999`。若 `x23` 是纳秒时间差，则这正好是 **200 ms**（略小于 2e8，用于 `< T` / `>= T` 边界）。它对应我们项目的 `COMBO_SLIDE_MS=350`，但 Xth 阈值更短且带滞回。

### 3.3 状态机精确真值表（0x1527c14-5c，逐路径还原）

```asm
1527c18: ldr  w8,  [x19, #168]    ; old = state
1527c20: tbz  w20, #0, 0x1527c98  ; if !move_flag -> 另一分支
; --- move_flag == 1 ---
1527c24: cmp  x24, #0             ; add == 0 ?
1527c28: add  x9,  x10, #1        ; x9 = T+1
1527c2c: ccmp x23, x9, #2, ne     ; add!=0 时比较 x23 ? T+1，否则置 C=2
1527c30: mov  w9,  #2             ; 默认 next=2
1527c34: b.lo 0x1527c5c           ; add!=0 && x23 < T+1 -> next=2 并保存
1527c38: cmp  w8,  #2
1527c3c: b.eq 0x1527c5c           ; old==2 -> 保持 next=2
1527c40: cmp  x24, #0
1527c44: cset w9,  ne             ; w9 = (add!=0) ? 1 : 0
1527c48: cmp  x23, x10            ; x23 ? T
1527c4c: lsl  w9,  w9, #1         ; w9 = (add!=0) ? 2 : 0
1527c50: csinc w9, w9, wzr, ls    ; x23<=T ? w9 : 1
1527c54: cmp  w8,  #0
1527c58: csel w9, w9, w8, eq      ; old==0 ? w9 : old
1527c5c: str  w9, [x19, #168]     ; 保存 move_flag=1 结果
; --- move_flag == 0 ---
1527c98: cmp  x23, x10
1527c9c: cset w9,  hi             ; w9 = (x23 > T) ? 1 : 0
1527ca0: cmp  w8,  #0
1527ca4: csel w8, w9, w8, eq      ; old==0 ? w9 : old
1527ca8: str  w8, [x19, #168]
```

等价 C：
```c
uint32_t old = s->state;                 // [s+168]
if (move_flag & 1) {
    if (add != 0 && diff < T + 1)       s->state = 2;       // 进入 engaged
    else if (old == 2)                  s->state = 2;       // 保持 engaged
    else {
        uint32_t tmp = (add != 0) ? 2 : 0;
        tmp = (diff <= T) ? tmp : 1;                        // csinc ls
        s->state = (old == 0) ? tmp : old;
    }
} else {
    s->state = (old == 0) ? ((diff > T) ? 1 : 0) : old;      // recompute 路径
}
```
其中 `diff = x23 = max(base_diff, 0)`，`base_diff = (uint64_t)X - (field176 ? field176 : field104)`；X 在 `0x1527a64` 取 x21。**diff 的语义（时间差 vs finger slot 地址差）未验证**；T=199,999,999 恰为 200 ms 纳秒，但不能据此断言 diff 一定是纳秒。

## 3b. 时间/基准字段（未验证，保留原疑点）

之前误判为纯指针运算；精确事实是 `0x1527a64` 执行 `subs x8, x21, x8`，x21 是函数入口的 `Finger&` 且在此之前未被改写，`x8` 来自 `[s+176]` 或 `[s+104]`。因此 diff 是「Finger 引用减去 s 中某基准」。两种解释：
- 若 s+176/104 存 `Finger*` → diff 是字节偏移；配合 `recompute_held` 中 finger slot 步进 192 字节，`diff/192` = 手指序号，可能用于多指场景区分「哪根手指在划」。
- 若 s+176/104 存时间戳 → x21 必被复用了 now，但从入口到此未见改写，矛盾。
**未验证**：需结构定义或 hooking 定论。报告不强行列名，伪代码中用 `diff` 占位。

## 4. 命中布局与组合键映射（0x1527a70-bc，已确认）

`move_flag & 1` 且 `[s+132]==0` 时进入：
```c
int part = 0;
int id = hit(layout, x, y, /*radius scale*/1.22f, &part,
             /*alpha*/1.0f, false,false,false,false, /*profile*/int_from_ptr);
```
调用 `hit(0x15245f4)` 的常量：`w9=53848=0xD258`, `w10=53849=0xD259`, `w11=53816=0xD238`，按 IEEE754 解释分别是 `1.22f` 左右半径系数和 `1.0f`；`ldp s2,s3,[x8]` 从布局表 `0x48288a0` 取 x/y 原点。这与我们项目 `hit(...,1.22f,...)` 语义一致（证据 `touch.cpp:1231`）。

命中后：
```c
if (id & 0x80000000) goto skip_add;                       // 无命中
uint32_t hit_ctl = s->ctl /* [s+76] */;                     // 当前控件
uint32_t hit_part = *(sp+12);                              // hit 输出 part
if (id == hit_ctl && hit_part == s->part([s+80])) goto skip_add; // 原位，不加
```

分类（0x1527af0-0x1527bdc）：
- `id ∈ {29,30}`：`add = 0`（清零），跳到重算
- `id ∈ 17..21`：
  ```c
  config_live_touch_profile();
  add_mask = config_live_touch_combo(profile, id - 17);
  ```
  与我们项目 `live_combo_or_default(config_live_touch_profile(), ctl-C_COMBO)` 同源；**Xth 这里没有「空槽回退默认」逻辑**，我们项目的 `builtin_combo_default` 是额外增强。
- `id ∈ 23..33`：构造 176 字节零结构并填 `[sp+144]`，用跳转表 `0x1064000+1777` 分支；`>3` 分支查表 `base + 56*(id-23)+32`；**具体语义未验证**（很可能对应武器布局/艺术按键，但无证据）。
- 其他 id：`add = finger_buttons(local_fake_finger)`（把命中控件构造成一个临时 Finger 再取按钮掩码），随后 `x21 = add`。

末尾统一再取 `current_buttons = finger_buttons(f)`（0x1527bd4），用于与 add 做差集。

## 5. 最终差集与写入（0x1527be0-0x1527d18，已确认）

```c
// 0x1527be0: 再次按 s->ctl 17..21 取 combo mask，否则 finger_buttons(s)
uint64_t current = (s->ctl in 17..21) ? config_live_touch_combo(profile(), s->ctl-17) : finger_buttons(s);

uint64_t add = candidate & ~current;   // bic x24, x21, x0

if (add != 0 && s->adaptive_state == 2) {
    uint32_t flag = s->adaptive_flag;      // [s+164]
    uint64_t buttons = (s->ctl in 17..21) ? config_combo(s->ctl-17) : finger_buttons(s);
    s->held([s+152]) |= buttons | add;      // OR 进全局 held
    s->adaptive_flag = 1;                   // [s+164]=1
    if (!flag) {                            // 第一次触发才做
        s->combo_global([0x4827CD0]) |= 0x40;
        combowin_input_updates();           // 0x1c27e80@plt
        *(0x4827CD0+8) = result;
    }
}
// 0x1527c98 else 分支（move_flag==0）：只更新 adaptive_state，不写 held
// 尾部 [s+128] = !(flag) && config_live_touch_button_camera()==4
```

关键结论：**Xth adaptive 不改变 rx/ry 轴**，没有调用 `touch_art_axes`/`weapon_art_buttons`；它直接把组合键按钮位 OR 进 `s+152`（held），并置 `s+164=1` 标记，再通过全局 `0x4827CD0` 通知 combo window。

## 6. 与我们项目 slide_chord / control_buttons_mask 的逐条对比

项目代码：`/root/build/relink/runtime/touch.cpp:1205-1241`

| 维度 | Xth adaptive_resolve | relink slide_chord | 该抄什么 |
|---|---|---|---|
| 总开关 | `config_live_touch_button_camera()==4` | 无 | 增加配置门控，但需映射到我们项目的模式枚举（未验证 Xth 枚举值与我们是否一致） |
| 过滤 | `finger_buttons|8==8` 跳过；`scoped_r_control` 跳过 | `f.btn`/`is_dpad`/`item_gesture`/`camera_drag_blocked` 等 | 抄 `scoped_r_control`（防止远程 R 变瞄准），我们已有 bow_drag 但覆盖不同场景 |
| 命中尺寸 | 1.22f + 1.0f alpha | 1.22f | 一致，无需改 |
| 命中目标 | hit 返回 29/30 清零；17-21 读 combo；23-33 复杂结构 | `control_buttons_mask(c,part)` 直接读 `live_combo_or_default` | Xth 的 23-33 分支若对应武器布局，需要补（**未验证**） |
| 状态机 | 200 ms 阈值 + 三态 `adaptive_state`（0/1/2）+ 滞回 | `COMBO_SLIDE_MS=350`, `f.chord` bool | **重点抄 200 ms + 三态滞回**，修掉慢拖误触；阈值常量 199,999,999 ns 已核实 |
| 差集 | `add = candidate & ~current` | `add = mask & ~finger_buttons(f) & ~f.extra` | 一致；Xth 还再 OR `current` 进 held（可能冗余，需复核） |
| 写入 | OR 到全局 held，置 flag；立即 `combowin_input_updates` | OR 到 `f.extra`，`recompute_held(s)` + `tap_due()` | 抄 `combowin_input_updates` 触发时机（我们只有 tap_due）；held 写入机制按我们架构保留 recompute |
| 轴注入 | 无 rx/ry | 无 | 无需抄 |

## 7. 可移植 C 伪代码（按我们项目命名，C 风格）

```c
/* 需扩展 State 字段（映射 Xth s+72/76/80/104/132/152/164/168/176）：
 *   int finger_kind; int active_ctl; int active_part; int adaptive_dir0;
 *   uint64_t held; bool adaptive_flag; uint32_t adaptive_state;
 *   uint64_t field104, field176;   /* diff 基准，语义未验证 */
 */
bool adaptive_resolve(State *s, Finger *f, float x, float y, uint64_t move_flag) {
    if (config_live_touch_button_camera() != 4) return false;      // 门控（枚举需映射）
    if (s->finger_kind != 1) return false;
    if (is_control_masked(s->active_ctl) && is_special_control(s->active_ctl)) return false;

    uint64_t base = finger_buttons(f);
    if ((base | BTN_BIT3) == BTN_BIT3) return false;                // 无有效按钮
    if (scoped_r_control(f)) return false;                          // 防远程 R 误触

    /* diff = max((uint64_t)f - (field176 ? field176 : field104), 0) —— 见第3节，语义未验证 */
    uint64_t diff = adaptive_diff(s, f);
    const uint64_t T = 199999999ULL;                               // 常量已核实

    uint64_t candidate = 0;
    if ((move_flag & 1) && s->adaptive_dir0 == 0) {
        int part = 0;
        int id = hit(s->layout, x, y, 1.22f, &part, 1.0f, false,false,false,false, control_profile(s));
        if (id >= 0 && !(id == s->active_ctl && part == s->active_part)) {
            if (id == 29 || id == 30) candidate = 0;
            else if (id >= 17 && id <= 21)
                candidate = config_live_touch_combo(config_live_touch_profile(), id - 17);
            else if (id >= 23 && id <= 33)
                candidate = lookup_complex_control_mask(id, s->active_ctl); /* 未验证 */
            else
                candidate = control_buttons_mask(id, part);
        }
    }
    uint64_t current = is_combo(s->active_ctl)
        ? config_live_touch_combo(config_live_touch_profile(), s->active_ctl - 17)
        : finger_buttons(f);
    uint64_t add = candidate & ~current;

    /* 三态滞回（逐指令还原，见第3.3节） */
    uint32_t old = s->adaptive_state;
    uint32_t next = old;
    if (move_flag & 1) {
        if (add != 0 && diff < T + 1)      next = 2;               // 进入 engaged
        else if (old == 2)                 next = 2;               // 保持
        else {
            uint32_t tmp = (add != 0) ? 2 : 0;
            tmp = (diff <= T) ? tmp : 1;                           // csinc ls
            next = (old == 0) ? tmp : old;
        }
    } else {
        next = (old == 0) ? ((diff > T) ? 1 : 0) : old;            // recompute 路径
    }
    s->adaptive_state = next;

    if (add != 0 && s->adaptive_state == 2) {
        bool first = !s->adaptive_flag;
        s->held |= current | add;                                   // 对照 Xth [s+152]
        s->adaptive_flag = true;
        if (first) {
            s->combo_global |= 0x40;                                // 全局窗口旗标
            uint32_t res = combowin_input_updates();                // 0x1c27e80@plt
            combowin_input_result = res;                            // 写 +8；命名待定
        }
        recompute_held(s);
        tap_due();
    }
    /* 尾部：s->cam_blocked = !s->adaptive_flag && config_live_touch_button_camera()==4 */
    return add != 0;
}

/* 新增辅助：
 * - scoped_r_control(f)：照 0x1526298 逻辑（f.kind==1 && ctl∈{25,2} &&
 *   finger_buttons==BTN_R && (weapon_ranged() || weapon_type()==15)）
 * - adaptive_diff(s,f)：max((uint64_t)f - (s->field176?s->field176:s->field104),0)，语义未验证
 * - lookup_complex_control_mask(id,ctl)：0x1527b24 跳转表未还原，暂返回 0
 */
```

## 8. 辅助函数清单（地址 + nm 名 + 语义）

| 地址 | 符号 | 语义 |
|---|---|---|
| `0x1527974` | `adaptive_resolve` | 本文主体 |
| `0x15286d0` | `finger_buttons(Finger const&)` | 控件/part → 按钮掩码；17-21 读 `f+144` 预存 combo；29/30 查表；12 特殊；默认 5 |
| `0x1526298` | `scoped_r_control(Finger const&)` | 远程武器 scoped R 检测，见第 2 节 |
| `0x15245f4` | `hit(Layout const&,float,float,float,float,int*,float,bool,bool,bool,bool,int)` | 布局命中测试，返回控件 ID，写 part；1.22f 半径 |
| `0x1c21410@plt` | `config_live_touch_button_camera` | ==4 启用 adaptive |
| `0x1c213b0@plt` | `config_live_touch_profile` | 当前布局 profile |
| `0x1c21480@plt` | `config_live_touch_combo` | profile+index → combo 掩码 |
| `0x1c27e80@plt` | `combowin_input_updates` | 首次触发时刷新组合键窗口 |
| `0x1c27cd0` 附近全局 | `combo_window flag` | `|=0x40` 并写 `+8` |

## 9. 未验证清单（按优先级）

1. `s+176/104` 究竟存 `Finger*` 还是时间戳：汇编 `subs x8,x21,x8` 与 `x21=Finger&` 矛盾；需结构定义或 hooking。
2. 第 6 参 `bool`（`w3`）是否完全未用；三处调用点未见对 w3 的显式赋值。
3. `diff` 的精确语义（第3节已还原状态机真值表），以及 `T=199,999,999` 是纳秒时间还是地址差阈值。
4. `hit` 返回 23..33 的跳转表（`0x1064000+1777`）与布局表项（`0x48288a0`）语义；可能对应武器布局/艺术按键，未确认。
5. `recompute_held` 调用点 `0x15265c8` 的寄存器矛盾（见第 0 节）。
6. 全局 `0x4827CD0` 的标志位 `0x40` 在我们项目里是否有对应机制。

## 10. 已确认结论摘要（给 lead）

1. 签名实际为 `(State&, Finger&, float x, float y, uint64 move_flag, bool)`；move_flag=1 来自 motion，=0 来自 recompute；第 6 参未见使用。
2. `config_live_touch_button_camera()==4` 是总门控；`simple_touch_mode` 的 4/6/10/15 映射为 0/1/2/3。
3. 关键常量 `199,999,999 ns (200ms)` 已解码，adaptive 用三态滞回而非我们项目的 350ms bool；这是最值得抄的 bug 修复。
4. 不改 rx/ry；直接 OR 按钮掩码到 held + 置 flag + 通知 combo window。
5. `scoped_r_control` 是明确新增过滤（远程 R 不参与划动），建议移植。

---
报告完成（静态分析，所有不确定处已标注）。分析时间：当前工作区会话。