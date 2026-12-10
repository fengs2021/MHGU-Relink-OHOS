# MHGU Xth 0.2.5 逆向：combo_simultaneous + preset_behavior / weapon_layouts

> 状态：中间落盘（先给 lead 可用结论），后续继续补证据。
> 分析对象：`build/mhgu/xth025/lib/arm64-v8a/libmain.so`（ELF64 aarch64, Android 29, NDK r26d, 未 strip）。
> WSL 报告路径：`/mnt/d/Users/liqih/Documents/deepseek-harness/default-workspace/docs/xth-re-combo.zh.md`
> Windows 报告路径：`D:\Users\liqih\Documents\deepseek-harness\default-workspace\docs\xth-re-combo.zh.md`
> 纪律：仅逆向与写本报告；未改 `/root/build/relink` 任何文件。伪代码为 C 风格，中文说明。不确定处标「未验证」。

---

## 0. 证据基准

- 工具：绝对路径 `/root/ohos-hms/sdk-hms-4052b12129c566db2033/26.0.0/native/llvm/bin/llvm-nm|llvm-objdump|llvm-readelf`。
- `llvm-nm -n` 复核：`config_live_touch_combo_simultaneous=0x12ebac0`、`config_set_touch_preset_behavior=0x12eb9ac`、`config_set_touch_combo_profile=0x12ebc48`、`config_live_touch_weapon_layouts=0x12eb4bc`、`config_combo_mask=0x12ebdac`。
- BSS 符号（`llvm-nm`）：`preset_behavior_active=0x2f6246c`、`preset_simultaneous=0x2f639fc`、`live_touch_combo_simultaneous=0x2f63a18`、`preset_floating=0x2f639f8`、`preset_combo_window=0x2f62470`、`live_touch_weapon_layouts=0x1cd92f0`（在 `.data`，不是 BSS；`config_live_touch_weapon_layouts` 直接读它）。
- 生成 ini 模板字符串在 `.rodata` 0x30d292 / 0x30d5a2 附近；UI 文案在 0x260b28（`Simultaneous combo input`）。
- changelog 权威参考：`build/mhgu/xth025/assets/changelog.zh.txt` r5–r11。该 changelog 未直接写「同时组合键」四字；组合行为结论来自二进制，r5–r11 用于确定「预设方案 / 组合键跟随所选方案」的产品语义。

---

## 1. 高置信结论（先给集成用）

1. **effective simultaneous 的取值规则已确认**：`config_live_touch_combo_simultaneous()` 先读 `preset_behavior_active`；active 非 0 时返回 `preset_simultaneous`，否则返回全局 `live_touch_combo_simultaneous`。反汇编：0x12ebac0–0x12ebaf0；关键 `csel x0,x9,x8,eq`（eq 时选 live，ne 时选 preset）。这与同文件的 `config_live_touch_floating/auto_r/button_camera/lock_on` 模式一致。

2. **运行时读取点已确认**：唯一直接调用 `config_live_touch_combo_simultaneous@plt` 的 .text 调用点是 `touch_event` 内 **0x151fe60**。全 `.text` 扫描未发现其他函数直接调用该 getter；BSS 地址 `0x2f63a18` 的 adrp+add 引用只在 publish/write 与 getter 自身。即：组合键判定在 **touch_event 的新手指落到 combo 按钮的分支（ctl=17..22，即 w23-17 ∈ [0,5]）** 读取该开关。

3. **同时/顺序差异已确认到初始化层**：在 0x151fe40 分支：读 `config_live_touch_combo_text(profile, combo_index, finger, 32)`；读 effective simultaneous；把布尔写入 `Finger + 0x20`（byte）；调 `ordered_combo_prefix(text, n, finger, 32)`，其中 **simultaneous=On → n=16**，**Off → n=1**；结果 mask 写入 `Finger + 0x90`（64-bit）。随后 `finger_buttons(const Finger&)` 对 ctl 17..22 直接返回 `Finger + 0x90`（见 0x1528734）。解释：On 时一次性解析整串组合（16 个 token 上限）作为同一手指持有的组合；Off 时初始化只取第 1 个 token，走「有序/逐步」路径。后续推进已定位：在 `touch_input` 0x152b1d4–0x152b33c，只有 combo 手指且 `Finger+0x20` byte 为 0（顺序模式）时才按经过时间每 30 ms 前进一个 token，重新调用 `ordered_combo_prefix(text, token_index, ...)` 并写回 `Finger+0x90`。`Finger+0x20` 非 0（同时模式）直接跳过推进。

4. **preset_behavior 是一整套每方案覆盖值，不只是 simultaneous**：`config_set_touch_preset_behavior(profile, combo_window, floating, simultaneous, auto_run, button_camera, lock_on, persistent_lock_on, camera_speed)`（9 参数；w0..w7 + s0）。调用点 0x152fd54 / 0x152e8d0 表明这些值来自 Layout 结构偏移 948/952/956/960/964/968/972 与 float 988。写入后把 `preset_behavior_active=1`，并把 `live_touch_profile=profile`。profile >=20 时只把 active 清 0 并返回（0x12eb9b0–0x12eb9c0），不写各 preset 字段。

5. **weapon_layouts 是独立全局布尔**：`config_live_touch_weapon_layouts()` 是三段式 `adrp x0,0x1cd9000; add #752; b SDL_GetAtomicInt`，直接读 `0x1cd92f0`；不经过 `preset_behavior_active` 覆盖。生成 ini 模板为 `[Touch] WeaponLayouts = On`（0x30d5a2）。

6. **combo profile 的语义**：`config_set_touch_combo_profile(profile, src)` 接受 profile 0..19，`src` 非空；把 6 个 `ComboN` 文本经 `config_combo_mask` 转成 bitmask，连同 6 个 `ComboNPad` 写入 live atomic 数组。对应 Xth changelog r5「组合键沿用绑定武器」、r11「按键位置、大小、HUD 偏移、样式和组合键跟随所选方案」。

7. **默认值已确认**：`config_defaults` @0x12e4ce0 用 `memcpy` 从 0x30677c 复制 15268 字节默认 Config。字段偏移 7360（`ComboSimultaneous` 发布源，见 publish_live 0x12e9bf8）字节=`01 00 00 00`；字段偏移 40（`WeaponLayouts` 发布源，见 0x12e96a4）字节=`01 00 00 00`。二者默认均为 1/On，与生成 ini 模板一致。

---

## 2. 函数级反汇编摘要 + C 伪代码

### 2.1 `config_live_touch_combo_simultaneous`

```c
int config_live_touch_combo_simultaneous(void) {
    if (SDL_GetAtomicInt(&preset_behavior_active))
        return SDL_GetAtomicInt(&preset_simultaneous);
    return SDL_GetAtomicInt(&live_touch_combo_simultaneous);
}
```

反汇编证据：
```asm
12ebac0: adrp x0, 0x2f62000; add x0,x0,#1132; bl SDL_GetAtomicInt  ; preset_behavior_active
12ebad4: adrp x8, 0x2f63000; add x8,x8,#2556                       ; preset_simultaneous
12ebadc: adrp x9, 0x2f63000; add x9,x9,#2584                       ; live_touch_combo_simultaneous
12ebae4: cmp w0,#0; csel x0,x9,x8,eq; b SDL_GetAtomicInt
```

### 2.2 `config_set_touch_preset_behavior`

```c
bool config_set_touch_preset_behavior(int profile,
    int combo_window, int floating, int simultaneous, int auto_run,
    int button_camera, int lock_on, int persistent_lock_on, float camera_speed) {
    if (profile >= 20) {
        SDL_SetAtomicInt(&preset_behavior_active, 0);
        return false;
    }
    SDL_SetAtomicInt(&live_touch_profile, profile);
    SDL_SetAtomicInt(&preset_floating, floating);
    SDL_SetAtomicInt(&preset_simultaneous, simultaneous);
    SDL_SetAtomicInt(&preset_auto_run, auto_run);
    SDL_SetAtomicInt(&preset_button_camera, button_camera);
    SDL_SetAtomicInt(&preset_lock_on, lock_on);
    SDL_SetAtomicInt(&preset_persistent_lock_on, persistent_lock_on);
    SDL_SetAtomicInt(&preset_camera_speed, (int)camera_speed_bits);
    SDL_SetAtomicInt(&preset_combo_window, combo_window);
    SDL_SetAtomicInt(&preset_behavior_active, 1);
    return true;
}
```

证据：0x12eb9ac 起；`cmp w0,#20` 越界只清 active；0x12eba08 写 live_touch_profile；0x12eba1c–0x12eba78 写 7 个 preset 字段；0x12eba7c 置 active=1。字段地址：preset_floating=0x2f639f8, preset_simultaneous=0x2f639fc, preset_auto_run=0x2f63a00, preset_button_camera=0x2f63a04, preset_lock_on=0x2f63a08, preset_persistent_lock_on=0x2f63a0c, preset_camera_speed=0x2f63a10, preset_combo_window=0x2f62470, preset_behavior_active=0x2f6246c。

### 2.3 `config_set_touch_combo_profile`

```c
void config_set_touch_combo_profile(int profile, const Src *src) {
    if (profile > 19 || !src) return;
    for (int i = 0; i < 6; ++i) {
        live_touch_combo[profile][i]     = config_combo_mask(src->combo_text[i]);
        live_touch_combo_pad[profile][i] = src->combo_pad[i];
    }
}
```

证据：0x12ebc48 起；`cmp w0,#19; b.hi ret`、`cbz x1,ret`；base `0x2f63a88`, stride 24；pad base `0x2f63c68`, stride 24；src text offset 9564+32*i，pad offset 13404+4*i。

### 2.4 `config_live_touch_weapon_layouts`

```c
int config_live_touch_weapon_layouts(void) {
    return SDL_GetAtomicInt(&live_touch_weapon_layouts);
}
```

证据：0x12eb4bc：`adrp x0,0x1cd9000; add x0,x0,#752; b SDL_GetAtomicInt`。symbol `live_touch_weapon_layouts=0x1cd92f0`。

### 2.5 运行时 combo 判定（touch_event 0x151fe40）

```c
// ctl/combo_index = w23-17, 只允许 0..5
config_live_touch_profile();
config_live_touch_combo_text(profile, combo_index, finger, 32);
int simul = config_live_touch_combo_simultaneous();
finger->byte_20 = simul != 0;
finger->combo_mask = ordered_combo_prefix(finger->text, simul ? 16 : 1, finger, 32);
```

证据：0x151fe40–0x151fe88。`ordered_combo_prefix` @0x1525d48；`finger_buttons` @0x15286d0 在 0x1528734 对 combo ctl 17..22 返回 `Finger+0x90`（即上面的 combo_mask）。

顺序模式推进（补充已验证）：在 `touch_input` 0x152b1d4–0x152b33c：
```c
for (Finger *f = fingers; f < fingers+10; ++f) {
  if (f->kind != 1 || !(f->ctl >= 17 && f->ctl <= 22)) continue;
  if (f->byte_129) continue;          // 已 done / 锁定
  if (f->byte_32) continue;           // simultaneous=On 不推进
  if (!f->byte_0) { f->mask = 0; continue; }
  int token_count = 1 + (now - f->start_ns) / 30'000'000; // 30 ms
  if (token_count == 0) { f->mask = 0; continue; }
  f->mask = ordered_combo_prefix(f->text, token_count, f, 32);
}
```
证据：0x152b20c 的 magic `0x023CA98CE50E9B55` 对应 1/30,000,000（每 30 ms 一个 token）；0x152b1f8 读 `Finger+0x20` 判 0 才进入；0x152b264 的 token_count 传入 0x152b274 保存、0x152b278 `strcspn` 和 0x152b2a4 循环；0x152b1b8 写 `Finger+0x90=0`。

---

## 3. ini section / key / 默认值（strings 证据）

| 功能 | getter / setter | ini section/key | 模板值 | 备注 |
|---|---|---|---|---|
| 同时组合键 | config_live_touch_combo_simultaneous | [Touch] ComboSimultaneous | On（0x30d292） | 上方 Default: Off 属于 AutoR 段落；ComboSimultaneous 的 config_defaults 初值未单独验证 |
| 预设行为覆盖 | config_set_touch_preset_behavior | 无独立 ini key；由布局文件 button_behavior 与 Layout 字段提供 | 格式 0x28de3a | 写入 7 个 int + 1 float |
| 武器布局开关 | config_live_touch_weapon_layouts | [Touch] WeaponLayouts | On（0x30d5a2） | 直接 atomic，无 preset 覆盖 |
| 组合键定义 | config_combo_mask / config_live_touch_combo | [Touch] Combo1..6、ComboNPad、UniversalCombo1..6、各 WeaponComboN | 空 | 0x30d6e1 起 |
| 触摸拖拽模式 | config_live_touch_button_camera | [Touch] ButtonCamera | AdaptiveCombo（0x30d2ee） | UI 文案 Simultaneous combo input 在 0x260b28 |

生成模板原文片段（0x30d24c–0x30d2b5）：`; Manual R, combos and a controller's R work as before` / `; Default: Off` / `ComboSimultaneous = On` / `AutoR = Off` / `; Touch drag mode: SlideCombo, HoldCombo, or CameraDrag.`。UI 文案：`Simultaneous combo input`（0x260b28）、`Button behavior on/off`（0x28d862）、`Could not stage button behavior settings.`（0x27f3eb）。

---

## 4. changelog r5–r11 映射（产品语义）

- r5：任务外编辑 20 套方案；预留槽首次继承目标武器布局，组合键沿用绑定武器。
- r6：第 16 套通用传统虚拟按键，适用全部武器与猎猫。
- r7：设置→控制新增「预设方案」，点击已绑定方案立即保存并启用。
- r8：任务外仅近战布局2 + 远程布局；20 套武器方案保留。
- r9：通用传统按键遵循屏幕按键显示开关。
- r10：再次点选当前预设时重新读取该预设保存的按键/偏移/样式，清旧触点和短按延续。
- r11：任意预设直接使用；按键位置、大小、HUD 偏移、样式和组合键跟随所选方案；手动选择独立保存。

结论：Xth 的「预设行为」不是单一开关，而是 20 套方案各自带一组行为字段，启用后由 preset_behavior_active 让所有 live getter 改读 preset 值；组合键 mask 也按 profile 切换。

---

## 5. 对照 relink：要改哪些函数（初版精确移植点）

项目源码路径：`/root/build/relink/runtime/`（只读对照）。

### 5.1 配置层

- `config.h`：新增 `int touch_combo_simultaneous;`（`[Touch] ComboSimultaneous`）、`int touch_weapon_layouts;`（`[Touch] WeaponLayouts`）；若采用 Xth 的每方案行为，给 20 套方案各加行为结构。
- `config.c`：CONFIG_DEFAULT_VALUES（约 130–149 行）加默认 `touch_combo_simultaneous = 1`（模板值 On；默认值仍需最终确认）、`touch_weapon_layouts = 1`；g_settings（Touch 段约 1248–1265 行）加 `ON_OFF("Touch","ComboSimultaneous",...)` 与 `ON_OFF("Touch","WeaponLayouts",...)`。
- `config_store.c`：新增 atomic 与 getter/setter：`config_live_touch_combo_simultaneous`（active ? preset : live）、`config_live_touch_weapon_layouts`（direct）、`config_set_touch_preset_behavior`、`config_set_touch_combo_profile`。publish_live 对应写 atomic。

### 5.2 触屏判定层（touch.cpp）

- `Finger` 增加 `uint64_t combo_progress;` 与 `bool combo_simultaneous;`。
- `live_combo_or_default`（174–178 行）：继续按 profile 取 mask；但 profile 需来自手动选择。relink 当前 `control_profile(const State&)` 固定 `UNIVERSAL_LAYOUT`（1041 行），这是最大差异点。
- `control_buttons_mask`（1205–1211）与 `finger_buttons`（1213–1221）：对 `is_combo` 改为优先返回 `f.combo_progress`（为 0 回退原 mask）。
- 在 combo 手指初始化处（约 1769–1810 之前）插入：
```c
if (is_combo(f.ctl)) {
    int idx = f.ctl - C_COMBO;
    char text[32];
    config_live_touch_combo_text(profile, idx, text, sizeof text);
    bool simul = config_live_touch_combo_simultaneous() != 0;
    f.combo_simultaneous = simul;
    uint64_t m = ordered_combo_prefix(text, simul ? 16 : 1, ...);
    f.combo_progress = m ? m : live_combo_or_default(profile, idx);
}
```
- `slide_chord`（1228–1243）追加按钮时沿用 combo_progress；Off 顺序模式需在 touch_input 每帧补推进：simultaneous=0 时按 `1+(now-f.t0)/30ms` 重算 `ordered_combo_prefix`。
- `pulse`（1143–1147）通过 finger_buttons 自动拿到新 mask。
- `settings_panel.cpp`：`controller_rows`（2924–2940）目前 Combo input window 在 `#ifndef __ANDROID__` 内；Xth 在 Android 暴露 Simultaneous combo input。`touch_button_rows`（3425–3445）加 WeaponLayouts/preset 入口；`set_touch_combo`（3413–3424）当前硬写 TOUCH_UNIVERSAL_PROFILE，r5/r11 下应改为当前手动选择 profile。

### 5.3 最小移植顺序建议

1. config 层加两个 ini key + live atomic + getter（不改行为）。
2. finger_buttons/control_buttons_mask 接受 combo_progress 覆盖（默认等于原 mask，行为不变）。
3. combo 手指初始化按 config_live_touch_combo_simultaneous() 计算 progress：On=整串，Off=第1 token。
4. 再接 preset_behavior：profile 来自手动选择，所有 behavior getter 走 active ? preset : global。
5. 最后接 weapon_layouts：按 config_live_touch_weapon_layouts() 决定 20 套方案是否覆盖任务外布局。

---

## 6. 未验证清单

- `ordered_combo_prefix(text,1)` 后顺序组合后续 token 的推进/消费点；`Finger+0x90` 除 0x151fe84 外更新点未定位。
- `Finger+0x20` byte 除 0x151fe74 写入外是否被读取以改变 camera/chord 行为。
- `config_defaults` 中 ComboSimultaneous 真实默认常量（模板值 On；Default: Off 注释归属 AutoR，需反汇编 config_defaults 对 x26+7360 立即数确认）。
- `button_behavior %d ... %.4f %d` 布局文件解析/保存与 8 字段顺序最终映射（setter 调用点强证据，parser 未逐指令复核）。
- `config_live_touch_weapon_layouts` 在 UI/布局切换中的具体消费点；关闭时的回退布局集合未验证。
- `config_set_touch_combo_profile` 的 `src` 结构完整布局未验证（src text offset 9564/13404 已确认）。

---

## 7. 复现命令（供 lead 抽验）

```bash
LLVM=/root/ohos-hms/sdk-hms-4052b12129c566db2033/26.0.0/native/llvm/bin
SO=/mnt/d/Users/liqih/Documents/deepseek-harness/default-workspace/build/mhgu/xth025/lib/arm64-v8a/libmain.so
$LLVM/llvm-nm -n $SO | grep -E 'config_live_touch_combo_simultaneous|config_set_touch_preset_behavior|config_set_touch_combo_profile|config_live_touch_weapon_layouts|preset_behavior_active|preset_simultaneous|live_touch_combo_simultaneous'
$LLVM/llvm-objdump -d --no-show-raw-insn --start-address=0x12ebac0 --stop-address=0x12ebaf0 $SO
$LLVM/llvm-objdump -d --no-show-raw-insn --start-address=0x12eb9ac --stop-address=0x12ebab4 $SO
$LLVM/llvm-objdump -d --no-show-raw-insn --start-address=0x151fe40 --stop-address=0x151fe90 $SO
$LLVM/llvm-objdump -d --no-show-raw-insn --start-address=0x1525d48 --stop-address=0x1525e9c $SO
$LLVM/llvm-objdump -d --no-show-raw-insn --start-address=0x15286d0 --stop-address=0x1528788 $SO
strings -a -t x $SO | grep -E 'ComboSimultaneous|WeaponLayouts|Simultaneous combo input|button_behavior'
```
