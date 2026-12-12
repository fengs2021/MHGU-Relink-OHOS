# OHOS 端性能 / 功耗调度优化（2026-12-12）

目标：在不牺牲帧率的前提下降低手机的耗电。做法是工作在**调度与呈现层**，不是改 ini 里的画质开关。

## 一、最终结构

新增 `runtime/plat_affinity.c`（编译进 core），加几个平台接口（`runtime/platform.h`）：

```c
void plat_affinity_init(void);              // 探测一次 CPU 拓扑
void plat_affinity_apply_current(int cls);  // 0=小核 1=中核 2=大核
void plat_affinity_guest(int core, int prio); // 按 guest 线程的 (ideal core, priority) 放置
void plat_affinity_set_full(void);          // 把自己放回全部在线核
void plat_qos_set(int level);               // 系统 QoS：0 background .. 5 user-interactive
```

### 1. 拓扑探测

读 `/sys/devices/system/cpu/online` 和每核 `cpufreq/cpuinfo_max_freq`，按频率分档（档内相差 5% 以内
算同一档）：最高档=大核，最低档=小核，中间=中核。cpufreq 读不到时（沙箱里常见）退回按
`topology/core_cpus_list` 聚簇。

这台手机实测（HarmonyOS，14 核在线）：

```
[affinity] 14 cpus, 3 tiers: t0=[12,13] t1=[6,7,8,9,10,11,4,5] t2=[2,3,0,1] little=4 mid=8 big=2
```

### 2. QoS（关键一步）

`OH_QoS_SetThreadQoS()`（`qos/qos.h`，libqos，API 12+）决定线程落在哪个 cgroup，也就是**能不能用大核**。
只用 `sched_setaffinity` 要大核会 EINVAL：应用的 cpuset 只有 0-5。设成 USER_INTERACTIVE 之后掩码
才扩到全部 14 核，框架也把应用提到前台调度组。

- 游戏主线程（core 3）→ `QOS_USER_INTERACTIVE`（5）
- 其余 guest 线程 → `QOS_DEFAULT`（2），高优先级（prio<28）→ `QOS_USER_INITIATED`（3）
- vsync 节奏线程 → `QOS_BACKGROUND`（0）
- BCn 贴图解码 → `QOS_UTILITY`（1）

### 3. 放置规则

游戏（Switch 语义）自己给每个线程报了 ideal core 和 priority，用它们来放：

- core 3（主 tick）或 priority ≤ 44（做实事的线程）→ 大核/快核档
- 其余（事件上睡觉的后台线程）→ 小核档
- vsync 节奏线程 → 小核（每帧才醒一次）

掩码一律与线程**实际可用集**求交（应用 cpuset 之外的核会让 `sched_setaffinity` 失败）。

### 4. 周期性重申

系统会周期性地把线程重新平衡回去，所以有一个监视线程每 250 ms 重新贴一次掩码。

## 二、实测结果（手机，测试版自动进任务后）

| 指标 | 优化前 | 优化后 |
| --- | --- | --- |
| 帧率 | **30**（早期映射把小核钉给主 tick 造成） | **61.4** |
| 线程掩码 | 全部 1,2,3（系统把应用压在小核） | 活跃线程 4-13，vsync 0-3 |
| 大核占用 | 0% | cpu12 24.7% / cpu13 12.7% |
| App CPU | 2.23 核 | 2.25 核（工作总量不变，只是换了核） |

落地后的线程分布：

```
68 个线程  0..13   （ArkTS 运行时 + 后台 guest 线程）
 3 个线程  4..13   （主 tick 与做实事的 guest 线程）
 1 个线程  0,1,2,3（vsync 节奏线程）
```

## 三、踩过的坑

- **别把 core==0 当成"后台"**：Switch 的 0 是"未指定"。早期按 core 0 → 小核映射，把主 tick 也
  钉在小核上，帧率直接掉到 30。
- **只申请 cpuset 之外的核会 EINVAL**，必须先求交。
- **QoS 要用系统的接口**，光调 `sched_setaffinity` 拿不到大核。
- **系统会重新平衡线程**，一次性设置会被冲掉，需要周期性重申。

## 四、还能做的（下一步）

1. **渲染分辨率**：现在内部分辨率 2330x1080、外框 2562x1186，GPU 显存池 878 MB。这是 GPU 侧最大的
   省电杠杆：降内部分辨率同时提高帧率。
2. **动态分辨率**：按帧时间自动缩放渲染倍率（帧率掉就降、有余量就升）。
3. **呈现模式**：MAILBOX（默认）让 GPU 一直渲染；FIFO + vsync 让 GPU 在帧间空转更少。
4. **帧率上限**：30fps 能把 GPU 功耗减半（代价是帧率）。
