# Xth 0.2.5 → 鸿蒙 v1 参照更新（2026-12-10）

## 背景
Xth（MHGU Xth 0.2.5）源码不公开，公开仓库 MHRelink/MHGU-XX-Relink 只是上游副本 + 联机 hub。
本次通过反汇编 Xth APK 的 libmain.so（aarch64，本地符号未 strip）逆向出 4 组功能，已落地到我们的 v1（relink 基座）。

## 逆向报告（3 份，全部基于二进制实证，未验证项已标注）
- docs/xth-re-adaptive.zh.md — adaptive_resolve 自适应划动（341 行）
- docs/xth-re-simple.zh.md — simple_touch_mode 简易触控 + config 字段
- docs/xth-re-combo.zh.md — combo_simultaneous 同时/顺序组合键 + preset_behavior

## 已落地到 v1 的改动
### 配置层（config.h / config.c / config_store.c）
- 新增 [Touch] 字段：
  - SimpleHeavy/Light/Bow/ProwlerRanged（简易触控开关，默认 Off）
  - Simple*Delay（默认 30）、Simple*Distance（默认 2）
  - ComboSimultaneous（默认 On）
- 新增 4 个 live accessor：config_live_simple_touch_enabled/delay/distance、config_live_touch_combo_simultaneous
- 修了 config_store.c 一处历史编译错误（ComboDefault 需 struct 标签）

### 触屏层（touch.cpp）
- Finger 新增 combo_mask / combo_simul / combo_t0
- 同时组合键：按下即持有整组；顺序组合键（ComboSimultaneous=Off）：每 30ms 多按一个 token
- finger_buttons 优先用 f.combo_mask
- slide_chord 加 scoped_r_control 过滤（远程武器按住 R 不参与滑动组合，Xth 0.2.5 实证）

### UI（settings_panel.cpp）
- 设置 → 控制 增加「Simultaneous combo buttons」开关

### 诊断
- weapon_art_buttons 增加一次性 ControlType 日志（确认绝对闪避方向机制）

## 关键结论：绝对闪避方向
上游 commit 3e549cf 实测 Control Type 0/1/2/3 共 21 种组合：
- type 0/3：方向来自十字键/右摇杆（按 directions 交换位决定）
- type 1/2：按键组合选槽（R+A+B / ZL+X 等）
**方向来自右摇杆或十字键，不是左摇杆。** 推左摇杆只会原地闪——这是操作方式，不是 bug。

## 逆向出的 Xth 3 态滞回（未落地，需真机验证后决定）
adaptive_resolve 用 200ms 阈值（199,999,999ns）+ 三态状态机（0/1/2）做滑动手势滞回，
比我们的 350ms 单次 bool 更能防慢拖误触。但 diff 基准语义（s+104/176）未完全验证，
冒然移植风险大，暂不改；报告 3.3 节有逐指令真值表，真机复测后可落地。

## 编译/构建要点
- 增量重编脚本：/root/build/mhgu-ohos/recompile-xth-fields.sh（config/config_store/weapon/touch/panel）
- 注意：hvigor 的 SyscapTransform 偶发 Get outputpath failed，清
  /root/mhgu-hap-build/proj/entry/build/default/intermediates/syscap 后重试可解
- relink core 必须显式重编 .o（recompile_touch.sh），relink_core_sync.sh 只链接
