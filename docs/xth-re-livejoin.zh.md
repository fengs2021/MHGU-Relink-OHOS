# MHGU Xth 0.2.5 libmain.so — 任务中途加入 / 掉线重连逆向报告

> 目标：把 Xth 的「任务中途加入（live join）+ 掉线重连」移植到鸿蒙 v1（relink 基座）。
> 本报告仅分析，不修改 /root/build/relink 任何代码。
> 二进制：build/mhgu/xth025/lib/arm64-v8a/libmain.so（aarch64 Android Bionic，本地符号未 strip）。
> 证据目录：build/mhgu/xth025/symbols-livejoin.txt、build/mhgu/xth025/disasm/*.txt、build/mhgu/xth025/parse_status.py、find_xrefs_exact.py。
> 约定：所有「未验证」标记表示仅凭静态反汇编无法 100% 确定语义（字段偏移/枚举值需动态或源码交叉确认）。

---

## 0. 结论速览

1. **live join 的状态机核心**位于 quest_live_join_poll@0x13c932c（3680 行反汇编），配合 quest_join_actor_poll@0x13c812c、quest_join_actor_begin@0x13c7150、quest_join_actor_place@0x13c8734。状态通过全局 g_lj_state@0x3355a38（偏移 0x2424）驱动，状态名表 15 项在 0x814ee4。
2. **权威判定**：quest_live_join_world_role@0x13c8d64 检查全局 pj_enabled@0x3355974(0x2452)、ldn_net_up@plt、本地/房主实体 ID（0x1A2C8/0x1A2C4 常量），返回本端是否为 world role（房主权威）。中途加入者由房主通过 quest_join_actor_place 放置。
3. **重连判定**：[livejoin] reconnect accepted slot=%u old_guid=%08x new_guid=%08x 的引用在 quest_live_join_poll+0x1818 (0x13cb448)：从 ldn_party 提供的 328B peer 记录取 new_guid，与实体表里的 old_guid 比较，不等则接受重连并更新 slot mask（pj_reconnect_mask@0x335a074 / pj_retiring_mask@0x335a078）。日志 [livejoin] retiring old connection actor slot=%u actor=%08x 也在同一 poll 中（xref 0x13cc6fc）。
4. **yuzu 重连时序**：yuzu_on_resumed@0x143f1b0 在连接状态==3（conn_thread 中置位）且清理特定 flag 后，从保存的连接信息读取 host/port/room，调用 yuzu_join@plt 重新加入并打印 [yuzu] resumed after a drop: rejoining %s:%u（xref 0x143f2e0）。这是传输层恢复触发的重新入会，与 quest 层的 live join 状态机是两个互补流程。
5. **大怪同步**：quest_live_join_block_monster_action@0x13c8c18 是「该怪物动作是否应被阻塞/本地不推进」的判定：链式表查找 + 状态字段 + ldrh @+0x1B6 >> 4 < 625 阈值。配合 lj_keep_host_monsters@0x13ce3a8（房主侧保留怪物状态并置同步 flag）和 lj_restore_initial_hp@0x13cf6c4（中途加入者按保存的初始 HP/状态恢复）构成完整同步链。
6. **试玩（trial）加入差异**：quest_join_trial_enabled@0x142a220 与 quest_join_trial_receive@0x142a228 都是直接 return 0 的空桩；quest_join_native_pair@0x142a230 也是空。Xth 0.2.5 实际执行的是 native pair + live join 路径，trial 加入在本版本是禁用/占位实现（未验证：是否在更高版本启用）。

---

## 1. 符号清单（llvm-nm 实测）

llvm-nm -C --defined-only 输出，类型 t/T/b/B：

| 地址 | 类型 | 符号 | 作用 |
|---|---|---|---|
| 0x13c7128 | T | quest_join_actor_pending | bitmask 查询 slot 是否 pending（w0<=3，位来自 0x3355924） |
| 0x13c7150 | T | quest_join_actor_begin | 发起加入：校验 ticket、构造 512B context、guest_call 多次、置 pending mask |
| 0x13c7f20 | T | quest_join_actor_status | 比较 ticket 结构（6 字段），返回 status 并可选输出 |
| 0x13c7fac | T | quest_join_actor_cancel | 取消：校验 ticket + 状态范围 5..7，ja_context 校验，trace_pointer |
| 0x13c812c | T | quest_join_actor_poll | 加入者侧状态机轮询（1→2→4→5→6，3/失败，超时） |
| 0x13c8734 | T | quest_join_actor_place | 房主侧放置加入者：校验坐标/token，分配 actor slot，写实体表，guest_call |
| 0x13c8c18 | T | quest_live_join_block_monster_action | 大怪动作阻塞判定（供 keep_host_monsters 调用） |
| 0x13c8d64 | T | quest_live_join_world_role | 权威判定（本端是否 world role / host） |
| 0x13c8ed8 | T | quest_live_join_status | 返回 15 种状态描述字符串 |
| 0x13c8f10 | T | quest_live_join_request | 请求开关：config_live_allow_live_join + pj_room_id + trial |
| 0x13c8fa4 | T | quest_live_join_receive | 两类网络包入队（328B slot 表和 312B inbox） |
| 0x13c932c | T | quest_live_join_poll | 主状态机：收包、重连判定、授权、放置、日志 |
| 0x142a220 | T | quest_join_trial_enabled | 空桩 return 0 |
| 0x142a228 | T | quest_join_trial_receive | 空桩 return 0 |
| 0x142a230 | T | quest_join_native_pair | 空桩 return 0（常见于 PLT 调用但本地实现为空） |
| 0x335a074 | b | pj_reconnect_mask | 重连 slot 掩码 |
| 0x335a078 | b | pj_retiring_mask | 退役旧连接掩码（未验证：与 reconnect mask 的精确语义分工） |

辅助（t 局部符号，同属 live-join 模块）：lj_admit@0x13cd5fc、lj_deny@0x13ccec4、lj_send@0x13cde60、lj_keep_host_monsters@0x13ce3a8、lj_prepare_peer_module@0x13cf330、lj_restore_initial_hp@0x13cf6c4、live_join_boot@0x13cfca0、lj_ui_poll@0x13ce630、pj_identity@0x13cff40、pj_room_id@0x13d075c、pj_select@0x13d0a40、pj_admit@0x13d0ba8、pj_emit@0x13d1d20、pj_task_running@0x13d08c0、yuzu_on_resumed@0x143f1b0、conn_thread@0x143ed80。

全局数据（bss）：join_actor@0x3355928、ja_pending_slots@0x3355924、lj_inbox@0x33559d0、lj_task_id@0x3355998、lj_request@0x33559a0、lj_world_guard@0x3355994、pj_inbox@0x3357128、pj_peers@0x3359b00、pj_count@0x3357124、pj_native_guid@0x33570cc、pj_native_ip@0x33570c8、pj_native_peer@0x33570c4。

---

## 2. 中途加入完整流程

### 2.1 状态机（g_lj_state@0x3355a38 = 全局 +0x2424）

状态名表（跳转表 0x814ee4，quest_live_join_status@0x13c8ed8 读取）：

| 值 | 中文字符串 | 含义 |
|---|---|---|
| 1 | 途中加入：等待任务发起者授权 | 已请求，等房主 admit |
| 2 | 途中加入：新玩家正在加载 | 授权通过，加者加载场景 |
| 3 | 途中加入：正在建立双方角色 | 双方角色/actor 建立中 |
| 4 | 途中加入：已放行联机，请确认双方互见 | 放置完成，联机生效 |
| 5–9 | 途中加入：未开始 | 未进入/中间态 |
| 10 | 无法加入：A须在狩猎任务且区域加载完成 | 前置条件不满足 |
| 11 | 无法加入：房主的任务队伍状态不满足条件 | host 侧状态不符 |
| 12 | 无法加入：该武器类型不受支持 | 武器校验失败 |
| 13 | 途中加入超时：加载前失败可重新点击 | deadline 到 |
| 14 | 途中加入失败：导出两端日志后重启 | 不可恢复失败 |

### 2.2 轮询点

- **主 poll**：quest_live_join_poll@0x13c932c，在 runtime 主循环每帧调用（未验证：调用点未在本次静态分析中定位，但函数名与 quest_flow_trace_init 相邻、且被 live_join_boot 引用链驱动）。入口做：
  - pj_room_id()：检查 network_backend + ldn_net_up + ldn_party 结果，用自定义 hash 算出非空 room id，非 0 才继续（0x13c9364–0x13c9450）。
  - 若 room_id==0 且首次进入，初始化状态与 lj_request 标志（0x13c9378–0x13c93b4）。
  - ldn_net_up() + ldn_party(sp+208, sp+336, 128)：拉取房间成员快照（0x13c93e0–0x13c9404）。
  - 从 ldn_party 的 party 记录计算 hash（w23）作为本端身份（0x13c9414–0x13c9450）。
  - 检查 lj_world_guard@0x3355994（房主锁）与实体表：若本端是 world role（host），进入 lj_task 授权流程（0x13c9624）；否则进入加入者流程（0x13c969c 起）。
- **加入者 poll**：quest_join_actor_poll@0x13c812c，由 quest_join_actor_place 在 0x13c88ec 通过 PLT 调用，也由主循环独立调用。状态 1（等待）用 plat_now_ns 与 join_actor.deadline@+72 比较，超时→状态 3 并打印超时日志（0x13c8258, 0x13c8680）。

### 2.3 谁持有权威（world role）

quest_live_join_world_role@0x13c8d64 的逻辑（C 伪代码，字段偏移按常量推算，未验证具体结构名）：

```c
// 0x13c8d64
bool quest_live_join_world_role(void) {
    if (!g_pj_enabled /* 0x3355..+0x2452 */) return false;
    EntityTable *t = g_entity_table;           // *(0x1cc9000+0x200)
    uint32_t self_ent = t->field[0x1A2C8 >> 2]; // 0x1A2C8 = 424*... 常量
    if ((self_ent & 3) != 0) return false;
    if (self_ent >= 0x1A2C8+...) return false;
    Entity *e = &t->base[self_ent];
    if (!plat_committed(e, &out_size) || out_size < e+80) return false;
    uint32_t next = t->field[0x1A2C4>>2];
    if ((next & 3) || next >= ...) return false;
    Entity *n = &t->base[next];
    if (!plat_committed(n, &out_size) || out_size < n+228) return false;
    if (t->flags[next][76] != 0xFF) return false;      // 特定标记
    if (t->actor_id[next] != g_pj_room_id /* +0x2456 */) return false;
    return ldn_net_up();                                // 0x13c8ec4
}
```

含义：房主（AP/host）且处于有效任务实体状态，并持有匹配的 room id 时才认为自己持有权威。非房主加入者此函数返回 0，因此只能走 quest_join_actor_begin 请求授权，不能自行放置。

### 2.4 新玩家放置 quest_join_actor_place@0x13c8734（C 伪代码）

```c
// 签名推测：bool place(HLEContext *ctx, JoinTicket *ticket, float xyz[3],
//                       u16 a3 /*低16位有效*/, u8 actor_type, u8 role_byte)
bool quest_join_actor_place(ctx, ticket, pos, a3, actor_type, role_byte) {
    if (!ticket || (a3 >> 16) != 0 || actor_type > 254 || role_byte > 3) return false;
    if (!ticket_matches_global(ticket, &g_join_actor /* 0x3355928 */)) return false;
    if (g_lj_state != 2) return false;                 // 必须处于「新玩家正在加载」
    if (!is_finite(pos[0..2]) || fabs(pos[i]) > LIMIT) return false; // 三个 float 范围校验
    if (!quest_join_actor_poll(ctx)) return false;      // 确认轮询状态一致

    EntityTable *t = g_entity_table;
    uint32_t slot = alloc_hle_slot(48, &g_actor_slot_counter /* 0x3355..+0x2448 */); // hle_alloc@plt
    if (slot invalid) { log(...); return false; }
    Entity *e = &t->base[slot];
    memset(e, 0, 32);
    e->pos_x = pos[0]; e->pos_y = pos[1]; e->pos_z = pos[2];
    e->u32_at32 = a3;
    e->u8_at34  = actor_type;
    e->u8_at35  = role_byte;
    guest_call(ctx, DISPATCH_0x1040A88 /* 4536<<16 | 0x88 */, slot_arg);
    memcpy(ctx->scratch_512, e, 512);
    // 读实体表做二次校验（多个偏移：28/48/4180/...）
    if (verify_entity_fields(t, ticket, actor_type)) {
        g_lj_state = 4;                                 // 已放行联机
        log("... joined ...");
        return true;
    }
    g_lj_state = 3;                                     // 建立角色失败
    return false;
}
```

关键证据：0x13c8818–0x13c88e4（float 校验）、0x13c8954–0x13c8a24（hle_alloc、写实体 + guest_call）、0x13c8bf8（g_lj_state=4）、0x13c8bbc（g_lj_state=3）。

### 2.5 加入者侧 begin@0x13c7150（C 伪代码）

```c
bool quest_join_actor_begin(ctx, JoinTicket *ticket) {
    if (g_lj_state != 0 || !ja_context(ctx, ticket, &a,&b,&c,&d)) return false;
    EntityTable *t = g_entity_table;
    uint32_t base = a;
    if (t->u8[base+80] != 2 || t->u8[base+85] || t->u8[base+82] || t->u8[base+50]) return false;
    if (!t->u8[base+5470]) return false;                 // 允许标志
    // 三段 dispatch_lookup 校验（0x46..0008, 0xFD..0000, 0xFD..0058, 0x2A9C..）
    // 多次 guest_call 设置上下文：角色类别、resident class、武器/装备等
    u64 deadline = plat_now_ns() + 0x7E7B0000 /* ~2.1s? 未验证单位换算 */;
    g_join_actor = *ticket; g_join_actor.deadline = deadline;
    atomic_or(g_ja_pending_slots, 1u << ticket->slot);   // 0x3355924
    guest_call(ctx, DISPATCH_0x1AC.., ...);
    return true;
}
```

关键点：ja_context 校验 ticket 一致性，dispatch_lookup 检查游戏内部类和 dispatch 表可用，guest_call 多次（0x13c7460/0x13c74b4/0x13c75f8/0x13c7634/0x13c76b0/0x13c7708/0x13c7740/0x13c7784），最后设置 deadline 与 pending bit。

---

## 3. 掉线重连

### 3.1 ldn 层收包：quest_live_join_receive@0x13c8fa4

接收两类包（x0+12 是方向/类型标志，为 1 直接忽略）：

- **328B 记录包**（w10 @x0+10 == 47322 && w2==328 && hdr==12857(0x3239)）：
  - 检查 x1+4..20 字段（w25==272, w24 ∈ 1..8 slot, w22<=3, w21!=0, w23!=0），即 slot、guid、role。
  - lock pj_peers@0x3359b00，写入 328B 表项（pj_count@0x3357124 <=31），并把 x1[0] 写入 guid_task@0x335a070[count]。
- **312B 包**（w2==312, hdr==12857, w9==18994(0x4A32), w8==268）：
  - 校验 slot<=11、role∈{1,8}、字段范围，写入 312B inbox（0x3355..+2512，count<=15），并记录 guid 到另一数组（0x3356...+3408）。

这两张表正是 quest_live_join_poll 后面遍历的「peer 快照」和「重连候选」。

### 3.2 reconnect accepted 判定（xref 0x13cb444，所属函数 quest_live_join_poll）

```c
// 0x13cb1f4..0x13cb528，发生在遍历 ldn_party 返回的 328B peer 记录循环中
uint32_t new_guid = peer->guid;                  // 来自 328B 包 x22+20
uint32_t old_guid = entity_table->field[...];   // w3 = t[base+u32*4]，实体表中旧 actor guid
if (ldn_join_has_peer(peer_id) && peer_matches(peer, t)) {
    if (old_guid != new_guid) {                  // 0x13cb264..0x13cb26c/0x13cb438..0x13cb43c
        fprintf(log, "[livejoin] reconnect accepted slot=%u old_guid=%08x new_guid=%08x\n",
                slot, old_guid, new_guid);        // 0x13cb444
        // 0x13cb468..0x13cb500：更新 pj_peers 表项（slot mask、guid、IP、LCV、deadline...）
        // 调用 ldn_hosting@plt 或写回 room_info
        pj_reconnect_mask |= 1u << slot;          // 推测 0x13cb480（未验证精确位）
    }
}
```

要点：判定条件是 old_guid != new_guid（不是相等）：同一 slot 上出现新 guid 表示「旧连接退役，新连接接管」，故打印 reconnect accepted。紧接着打印 [livejoin] retiring old connection actor slot=%u actor=%08x（xref 0x13cc6fc）是后续清理旧 actor 的阶段。pj_reconnect_mask@0x335a074 和 pj_retiring_mask@0x335a078 分工：前者标记本轮已接受重连的 slot，后者标记待退役旧连接（未验证精确语义，但反汇编中二者相邻且与 slot 位操作一起出现）。

### 3.3 yuzu_on_resumed@0x143f1b0 时序（C 伪代码）

```c
void yuzu_on_resumed(void) {                      // 0x143f1b0
    pthread_mutex_lock(&conn_mu);                 // 0x3496000+0x950
    if (conn.state != 3) goto unlock;             // 0x143f1e4: state==3 才处理
    u32 flags = *(0x3496000+0x9A4) & ~8;
    if (flags != 1) goto unlock;                   // 只保留 bit0 且等于 1
    if (!*(u8*)(0x34c8000+0x970)) goto unlock;     // 全局 resume 开关
    char host[64], room[65], token[128], name[33];
    SDL_strlcpy(host,   saved+0x32014, 64);        // 0x143f270: saved host
    SDL_strlcpy(room,   saved+0x32056, 65);        // 0x143f288: saved room
    SDL_strlcpy(token,  saved+0x32097, 128);       // 0x143f2a4
    SDL_strlcpy(name,   base+0x82, 33);            // 0x143f2b8
    u16 port = *(u16*)(base + 0x205C);             // 0x143f29c
    u8  flag = *(u8*)(base + 0x2148);              // 0x143f2d4
    pthread_mutex_unlock(&conn_mu);
    fprintf(log, "[yuzu] resumed after a drop: rejoining %s:%u\n", host, port); // 0x143f2e0
    yuzu_join(port, host, room, token, name, flag); // 0x143f314
}
```

conn_thread@0x143ed80 中状态置 3 的位置（0x143ec80 附近 set_error 路径）以及保存 host/port 的逻辑不在本次完整展开，但 yuzu_on_resumed 明确读取的是「已保存的连接信息」。时序：网络恢复事件 → conn.state==3 → 读取快照 → 日志 → yuzu_join 重建连接 → 之后进入 quest 层 pj_room_id / quest_live_join_poll 重新走房间同步。

---

## 4. 大型怪物血量/状态同步给中途加入者

### 4.1 quest_live_join_block_monster_action@0x13c8c18（C 伪代码）

```c
// 返回 true 表示该 monster action 需要被阻塞（本地不要推进/不要覆盖权威状态）
bool quest_live_join_block_monster_action(u32 actor_idx) {
    if (!g_pj_enabled) return false;                    // 0x13c8c40
    if ((actor_idx & 3) != 0 || actor_idx >= LIMIT) return false;
    EntityTable *t = g_entity_table;
    if (!plat_committed(&t->base[actor_idx], &sz) || sz < +46578) return false;
    u16 flags = *(u16*)(&t->base[actor_idx] + 46576);
    if (flags & (1<<12)) return false;                   // 已标记则跳过
    u32 monster_idx = *(u32*)(&t->base[actor_idx] + 5160);
    if ((monster_idx & 3) || monster_idx >= LIMIT) return false;
    Entity *m = &t->base[monster_idx];
    if (!plat_committed(m, &sz) || sz < m+440) return false;
    u16 raw = *(u16*)(m + 438);
    return (raw >> 4) < 625;                            // 0x13c8d24..0x13c8d30
}
```

### 4.2 lj_keep_host_monsters@0x13ce3a8（房主侧）

仅当 quest_live_join_world_role() 为真、且处于任务中（g_quest_phase >=4 && !=99）时执行：遍历实体表，对每个 big monster（block_monster_action(idx) 为真且其他 flags 匹配），设置：
- m->flags[0x7401?] OR 0x8（0x13c5b4）
- m->u8[0x7401] = 1（0x13c5cc）
- m->u8[0x1E50] = g_...（0x13c5d8）
- m->u8[0x1E40] = (global !=0) ? 1 : 0（0x13c5f4）

这些标记让 monster 的当前 HP/状态随 room 快照下发给中途加入者（未验证具体网络包字段名）。

### 4.3 lj_restore_initial_hp@0x13cf6c4（加入者侧）

当 g_phase==10 且 world-role 实体存在时，遍历最多 10 个 monster slot：
- 从每个 monster 的快照结构读取 HP/状态字段（偏移 +416/+424/+438/+46576/+23744/+940/+928/+1156/+1254/+1255/+1160..1248/+880/+884）。
- 若当前 HP < 计算出的初始 HP（w5 = max(1, saved_a * saved_b / saved_c)，0x13cfa44–0x13cfafc），则写回初始 HP（0x13cfafc str w9,[x10]）。
- 同时设置若干「已恢复」标记（0x13c7a4 附近的写回路径）。

移植含义：relink 需要在加入者加载完成后，把房主快照中的大怪 HP/动作状态灌入本地实体表；否则中途加入者会看到满血怪物，破坏一致性。

---

## 5. 试玩（trial）加入差异

- quest_join_trial_enabled@0x142a220: mov w0,#0; ret
- quest_join_trial_receive@0x142a228: mov w0,#0; ret
- quest_join_native_pair@0x142a230: 同为空桩（通过 PLT 调用，真实实现可能在其他 so 或版本）。
- quest_live_join_request@0x13c8f10 在 trial enabled 时打印不同日志（0x2ab2e2 61 字节），随后仍走同一 stlr w8,[x9] 设置请求标志。
- quest_live_join_poll@0x13c932c 在 0x13c96a4 / 0x13c98ac 两处检查 quest_join_trial_enabled@plt，为真时跳转到 trial 专用分支（0x13cc96c / 0x13c99a8）。

结论：本版本 trial 路径是空实现，移植时可以不做 trial 支持；trial 加入的差异主要在 UI 文案和请求开关，实际玩法路径由 native pair（LDN）承担。（未验证：PLT 目标是否在另一个模块有真实实现。）

---

## 6. 对照我们项目（relink）已有机制与缺口

### 6.1 已验证存在的等价机制

| Xth 机制 | relink 对应实现（路径/行号） | 状态 |
|---|---|---|
| LDN 房间成员加入/离开/同步 | runtime/net/ldn.c:630 room_sync_all、724/742/801 在 CONNECT/DISCONNECT/SYNC 后广播 NETINFO | 已实现 |
| 断连事件 | runtime/net/ldn.c:139 RLDN_DISCONNECT、728 case RLDN_DISCONNECT 清空 node、room_sync_all+signal_change | 已实现 |
| 重连保留传输 | runtime/net/ldn.c:927（crossplay_prepare 注释：existing connections retain transport until they leave; each reconnect reads the saved snapshot） | 已实现（仅 crossplay 配置快照，非 quest 状态快照） |
| 房间网络信息（含节点/IP/MAC/策略） | ldn.c:130–140 NETINFO_SIZE、NODE_SIZE=0x40、MAX_NODES=8 | 已实现 |
| 小怪同步 | runtime/net/emsync.c 全文（small monster sync、owner 判定、flood cap） | 已实现 |
| 大型怪 HP 同步 | runtime/hle/hpscale.c、partsync.c、hitsync.c | 已有模块（与 live-join 的「快照恢复」不同） |
| 任务入口 | runtime/main.c:100–108 初始化多个 hle 模块；实际 quest 入口在 runtime/hle/quickhunt.c（用户提到的 hle/quest*.c 文件在本仓库不存在） | 需按实际文件名接入 |

### 6.2 缺失项（逐条，含 Xth 地址与插入点）

| # | 缺失能力 | Xth 证据地址 | relink 插入点（建议） | 备注 |
|---|---|---|---|---|
| 1 | quest 层 live-join 状态机（1..14 状态、deadline、错误分支） | quest_live_join_poll@0x13c932c、状态表 0x814ee4 | 新文件或 runtime/main.c 主循环钩子：调用 livejoin_tick()；建议新建 runtime/net/livejoin.c + livejoin.h | 这是最大缺口；现有 ldn.c 只做房间层，不懂任务状态 |
| 2 | 任务内授权流程（房主 admit/deny，加入者 begin/pending） | lj_admit@0x13cd5fc, lj_deny@0x13ccec4, quest_join_actor_begin@0x13c7150, ja_pending_slots@0x3355924 | runtime/net/ldn.c 的 room_ldn_received 增加自定义包类型（如 RLDN_LIVEJOIN_REQ/ADMIT/DENY），或新 livejoin.c 收发函数 | 可复用 mhgu_room_send_ldn 通道（见 §7） |
| 3 | 新玩家放置（按房主权威写实体表坐标/角色/guest_call） | quest_join_actor_place@0x13c8734 | runtime/hle/quickhunt.c（任务实体创建处）或 runtime/hle/hpscale.c 附近新增 livejoin_place_actor()；需 hook guest_call/dispatch_lookup | 需要知道游戏内部实体结构偏移（Xth 用 offset 16/20/24/32/34/35，relink 需实测） |
| 4 | world role / 权威判定 | quest_live_join_world_role@0x13c8d64, ldn_net_up@plt, room id 校验 | runtime/net/ldn.c 暴露 ldn_is_host() / ldn_room_id()（现有 L.state==ST_AP_CREATED 即 host） | 半实现：ldn.c 已有状态机，缺 quest 语义包装 |
| 5 | guid 级重连接管（old_guid != new_guid 时更新 slot、retire 旧 actor） | quest_live_join_poll+0x1818 (0x13cb448), pj_reconnect_mask@0x335a074, pj_retiring_mask@0x335a078 | runtime/net/ldn.c 的 case RLDN_CONNECT（again 分支）与 case RLDN_DISCONNECT（728）之间新增 slot-guid 映射表；livejoin.c 提供 livejoin_on_peer_changed(slot, old_guid, new_guid) | ldn.c 当前按 IP 匹配（L.room_cip[i]），没有 guid 概念 |
| 6 | 传输恢复后重新入会（resumed after a drop） | yuzu_on_resumed@0x143f1b0, yuzu_join@plt | runtime/net/ldn.c 的连接状态恢复处（ST_STATION_CONNECTED 重建、vsock_network_down/up），runtime/main.c 主循环检测 resume 事件后调用 | relink 的 crossplay_prepare 只处理配置，不处理传输恢复 |
| 7 | 房主大怪状态标记广播 | lj_keep_host_monsters@0x13ce3a8, quest_live_join_block_monster_action@0x13c8c18 | runtime/net/emsync.c 的 emsync_tick@493 后追加 livejoin_keep_host_monsters()；hpscale.c 提供 HP 快照读写 | 与现有 emsync 不完全一样：这里是大怪初始状态快照，不是动作流 |
| 8 | 加入者初始 HP/状态恢复 | lj_restore_initial_hp@0x13cf6c4 | runtime/hle/hpscale.c 已有 HP 缩放钩子，增加 livejoin_restore_initial_hp() 在加入完成（status==4）时调用 | 需要与宿主保存的「房间初始 HP 快照」配对 |
| 9 | 328B/312B 两类 peer 包解析与队列 | quest_live_join_receive@0x13c8fa4 | runtime/net/ldn.c 的 room_ldn_received 增加两个 packet type，或 livejoin.c 的 livejoin_receive | 不一定照搬尺寸；但「slot/guid/role + 任务快照」两类消息语义必须保留 |
| 10 | live join UI 状态提示 | quest_live_join_status@0x13c8ed8 + 15 字符串 | runtime/overlay.cpp 或 runtime/hle/prompts.c 的提示系统 | 可选，但状态表可直接汉化复用 |

---

## 7. C 风格可移植伪代码（汇总）

```c
// ===== runtime/net/livejoin.h（建议新建） =====
typedef enum {
    LJ_IDLE=0, LJ_WAIT_ADMIT=1, LJ_LOADING=2, LJ_BUILDING=3, LJ_LIVE=4,
    LJ_ERR_NOT_QUEST=10, LJ_ERR_HOST_STATE=11, LJ_ERR_WEAPON=12,
    LJ_ERR_TIMEOUT=13, LJ_ERR_FATAL=14,
} LiveJoinState;

typedef struct {
    uint32_t slot, guid, role;
    uint8_t  ip[4];
    uint64_t deadline_ns;
    bool     pending, retiring, reconnect_accepted;
} LiveJoinPeer;

typedef struct {
    LiveJoinState state;
    uint32_t room_id, my_guid, my_slot;
    LiveJoinPeer peers[8];
    uint32_t reconnect_mask, retiring_mask;
    uint64_t deadline_ns;
    uint8_t  monster_snapshot[MAX_MONSTERS][SNAPSHOT_SIZE];
} LiveJoinCtx;
extern LiveJoinCtx g_lj;

// ===== runtime/net/livejoin.c（建议新建） =====
bool livejoin_is_host(void) { return ldn_state() == ST_AP_CREATED && ldn_net_up(); }

uint32_t livejoin_room_id(void) {           // 对应 Xth pj_room_id@0x13d075c
    if (!ldn_net_up()) return 0;
    if (!ldn_party_snapshot(&party)) return 0;
    if (party.node_count < 1 || party.node_count > 4) return 0;
    if (!party[0].valid) return 0;
    return hash_bytes(party[0].name, party[0].name_len) ?: 0;
}

void livejoin_request(void) {                // 对应 quest_live_join_request@0x13c8f10
    if (!config_live_allow_live_join()) return;
    if (!livejoin_room_id()) return;
    atomic_store(&g_lj.state, LJ_WAIT_ADMIT);
    mhgu_room_send_ldn(RLDN_LIVEJOIN_REQ, own_ip, host_ip, false, &req, sizeof req);
}

void livejoin_receive(uint8_t type, const uint8_t *data, uint32_t len) {
    // 对应 quest_live_join_receive@0x13c8fa4
    if (type == LJ_PEER_328 && len == 328) {
        parse_328(data, &peer);              // slot/guid/role/ip
        lock(); push_peer(&peer); unlock();
    } else if (type == LJ_INBOX_312 && len == 312) {
        parse_312(data, &inbox);             // 任务快照/初始 HP
        lock(); push_inbox(&inbox); unlock();
    }
}

void livejoin_tick(void) {                   // 对应 quest_live_join_poll@0x13c932c
    g_lj.room_id = livejoin_room_id();
    if (!g_lj.room_id) { reset_if_needed(); return; }
    ldn_party_snapshot(&party);
    if (livejoin_is_host()) {
        host_poll(&party);                   // lj_task/lj_admit/place
    } else {
        joiner_poll(&party);                 // begin/status/poll
    }
    process_reconnects(&party);
    process_monster_restore();
}

static void process_reconnects(Party *party) {
    for (each peer in party) {
        LiveJoinPeer *p = find_by_slot(peer.slot);
        if (!p) { add_peer(peer); continue; }
        if (p->guid != peer.guid) {          // 对应 0x13cb438 的 old_guid != new_guid
            log("[livejoin] reconnect accepted slot=%u old_guid=%08x new_guid=%08x\n",
                peer.slot, p->guid, peer.guid);
            g_lj.reconnect_mask |= 1u << peer.slot;
            p->retiring = true;              // 后续 retiring old connection
            p->guid = peer.guid;
            refresh_peer_snapshot(p, peer);
        }
    }
}

void livejoin_on_resume(void) {              // 对应 yuzu_on_resumed@0x143f1b0
    if (!saved_conn.valid) return;
    log("[yuzu] resumed after a drop: rejoining %s:%u\n", saved_conn.host, saved_conn.port);
    yuzu_join(saved_conn);                   // 或 ldn_reconnect()
    g_lj.state = LJ_WAIT_ADMIT;
}

void livejoin_place_actor(HLECtx *ctx, JoinTicket *t, float xyz[3]) {
    // 对应 quest_join_actor_place@0x13c8734
    if (!ticket_valid(t) || g_lj.state != LJ_LOADING) return;
    if (!finite_xyz(xyz)) return;
    uint32_t slot = hle_alloc_actor_slot();
    entity_set(slot, xyz, t->actor_type, t->role);
    guest_call(ctx, DISPATCH_PLACE_ACTOR, slot);
    g_lj.state = LJ_LIVE;
}

void livejoin_keep_host_monsters(void) {     // 对应 lj_keep_host_monsters@0x13ce3a8
    if (!livejoin_is_host()) return;
    if (!in_quest_with_monsters()) return;
    for (each monster in entity_table) {
        if (!monster_action_should_block(m)) continue;  // 对应 block_monster_action@0x13c8c18
        mark_monster_synced(m);
        save_monster_snapshot(&g_lj.monster_snapshot[m->idx], m);
    }
}

void livejoin_restore_initial_hp(void) {     // 对应 lj_restore_initial_hp@0x13cf6c4
    if (g_lj.state != LJ_LIVE) return;
    for (i = 0; i < MAX_MONSTERS; i++) {
        Snapshot *s = &g_lj.monster_snapshot[i];
        if (!s->valid) continue;
        uint32_t expect = max(1, (uint64_t)s->a * s->b / s->c);
        if (entity_hp(i) < expect) entity_set_hp(i, expect);
    }
}
```

### 移植步骤（按依赖顺序）

1. 新建 runtime/net/livejoin.h/.c，定义 LiveJoinCtx、状态枚举、livejoin_tick/receive/request/on_resume。
2. 在 runtime/net/ldn.c：room_ldn_received@line 669 的 switch 增加 RLDN_LIVEJOIN_REQ/ADMIT/DENY/PEER 分支，转发给 livejoin_receive()；case RLDN_CONNECT@line 728 的 again 分支和 case RLDN_DISCONNECT 增加 guid 级维护（现有按 IP 匹配的 L.room_cip[i] 不足以识别重连）；暴露 ldn_state() / ldn_room_id() / ldn_is_host() 供 livejoin 使用。
3. 在 runtime/main.c：主循环增加 livejoin_tick()（建议在 ldn_tick / emsync_tick 之后）。
4. 在 runtime/net/emsync.c：emsync_tick@line 493 后调用 livejoin_keep_host_monsters()（仅 host）。
5. 在 runtime/hle/hpscale.c：加入完成回调（status 变为 LJ_LIVE）时调用 livejoin_restore_initial_hp()。
6. 在 runtime/hle/quickhunt.c（任务实体创建处）：接入 livejoin_place_actor()，用 relink 实测的实体结构偏移替换 Xth 偏移。
7. 传输恢复：在 ldn.c 的 vsock_network_up / ST_STATION_CONNECTED 恢复路径调用 livejoin_on_resume()。
8. UI（可选）：runtime/hle/prompts.c 或 runtime/overlay.cpp 增加状态提示，复用 §2.1 的 15 条中文文案。
9. 验证：两台实例（host + joiner）进入同一任务 → joiner 触发 request → host 出现 admit → 双方互见 → host 杀怪使 HP 变化 → 加入者看到一致 HP → 断开 joiner 网络再恢复 → 日志出现 reconnect accepted 且 slot/guid 正确。

---

## 8. 未验证项清单

1. Xth 各实体字段的精确结构名和偏移（0x1A2C8、46576、5160、438 等）仅由常量反推，需动态调试或对照同版本 debugger 符号。
2. pj_reconnect_mask vs pj_retiring_mask 的精确位语义（本报告按「已接受/待退役」推断）。
3. quest_live_join_poll 中状态 5..9 的细分（状态表全是「未开始」，可能内部另有分支）。
4. quest_join_native_pair@0x142a230 在 PLT 调用处似乎有真实实现，但本地符号是空桩；真实实现可能在另一个 so 或被 JIT patch。
5. Xth 日志 [livejoin] runtime ready boot=%d 的 boot 参数含义未验证。
6. live join 主 poll 的调用频率与所属线程（主线程 vs 网络线程）未定位。
7. monster_snapshot 的具体字段布局（Xth 用 24B/48B/多段读取）需从 lj_restore_initial_hp 的保存侧函数（未完整反汇编）确认。
8. relink 侧 runtime/hle/quickhunt.c 是否是正确的任务实体插入点（用户提到的 quest*.c 在本仓库不存在），需项目工程师确认。
9. 328B/312B 包在 relink 的 mhgu_room_send_ldn 通道上的 MTU/可靠性限制未验证。

---

## 附录 A：证据索引

- 符号清单：build/mhgu/xth025/symbols-livejoin.txt（完整 nm 输出 .all）
- 反汇编：build/mhgu/xth025/disasm/{quest_live_join_*,quest_join_actor_*,lj_*,pj_*,yuzu_on_resumed,conn_thread}.txt
- 状态表解析：build/mhgu/xth025/parse_status.py（输出 15 条中文状态名）
- 字符串 xref：build/mhgu/xth025/find_xrefs_exact.py（reconnect=0x13cb444, resumed=0x143f2e0, retiring=0x13cc6fc, runtime=0x13cfc84, disabled=0x13c8f70）
- relink 源码对照：/root/build/relink/runtime/net/ldn.c（line 139/630–801/927）、/root/build/relink/runtime/net/emsync.c（line 493 起）