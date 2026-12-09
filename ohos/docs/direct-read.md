# 直读方案（游戏文件夹 + 配置文件夹都不复制进沙箱）

## 为什么以前要复制

HarmonyOS 的 picker 授权是"按 URI 授权"，早期实测发现某些目录（例如
`/storage/Users/currentUser/HO_DATA_EXT_MISC/MHGU`）用**原生 POSIX 路径**打不开，
于是做成"picker 选目录 → ArkTS 镜像进沙箱 → 游戏只读沙箱"。这条路可行但很重：
要复制几百 MB，还要双向同步、处理授权失效。

## 现在的认识（探针实测）

| 目录 | `fs.listFileSync(path)` | `openSync(path)` | 原生能否直读 |
|---|---|---|---|
| `Download/MHGU`（真实路径） | 22 项 ✅ | ✅ | **可以** |
| `HO_DATA_EXT_MISC/MHGU`（文件服务虚拟区） | ❌ | ❌（只有 URI 形式能用） | 不行 |

ArkTS 的 `fs.openSync(path)` 底层就是原生 `open()`，所以"ArkTS 能按路径打开"
⇒ "native 也能按路径打开"。**直读能不能成，取决于所选目录是不是真实路径。**

## 实现

1. **启动器**加开关「直读模式」（持久化在 pref `mhgu_direct`）。
2. 开启后：
   - `mhgu.start(filesDir, <游戏文件夹绝对路径>, sid, w, h, <配置文件夹绝对路径>)`
   - 同时 `setEnv('MHGU_DIRECT','1')`
3. **core_entry.cpp** 收到 `MHGU_DIRECT=1` 后把可写根全部指向配置文件夹：
   ```
   HOME / XDG_DATA_HOME / XDG_CONFIG_HOME / MHGU_HOME  -> <配置文件夹>
   MHGU_CONFIG   -> <配置文件夹>/mhgurecomp.ini
   MHGU_SAVE_DIR -> <配置文件夹>/Saves
   MHGU_CONTROL  -> <配置文件夹>/control.txt
   ```
   游戏文件本来就通过 `argv[1]`（= core_start 的 game 参数）解析，直读即生效。
4. **原生 POSIX 探测**：每次启动都写 `files/direct_probe.log`：
   ```
   direct=1
   game=[...]  config=[...]
   stat exefs/main -> 0 errno=0 size=...
   fopen exefs/main -> ok
   opendir game -> ok / <错误>
   opendir game/romfs -> ...
   opendir config/mods -> ...
   opendir config/Saves -> ...
   fopen config/.write_probe -> ok      ← 配置文件夹能不能原地写
   ```
   这行日志直接回答"这个文件夹行不行"。

## 判断标准

- `fopen exefs/main -> ok` + `opendir game/romfs -> ok` ⇒ 游戏文件夹可直读。
- `opendir config/mods -> ok` + `fopen config/.write_probe -> ok` ⇒ 配置文件夹可直读可写。
- 任何一项报 `Operation not permitted` / `No such file or directory` ⇒ 该目录是虚拟区，
  换一个真实路径（例如都放到 `Download/MHGU`、`Download/Game`），或退回沙箱镜像模式。

## 注意

- 直读模式下 `mhgurecomp.ini`、`Saves/`、`mods/`、`control.txt` 全部落在**配置文件夹**里，
  沙箱只留日志（ui.log / mhgu.log / direct_probe.log）。
- 重装 App 会清掉 picker 持久授权（见 ohos-pitfalls.md 坑 5），直读模式启动前同样要
  `checkPersistentPermission` 自检，失效就重选一次。

## 直读的两个致命细节（v176 修正，2026-12-09 实测）

### 1. 绝对不要设 `MHGU_SAVE_DIR`

`save_layout_init()` 开头就是：

```c
if (custom || getenv("MHGU_SAVE_DIR")) return;   // ← 设了就直接 return，g_saves 一直是空
```

而 fs.c 挂存档槽用 `save_layout_slot("save_0", ...)`：

```c
if (g_saves[0] && !strcmp(sub, "save_0")) { out = g_saves; return; }  // 正常：槽 = <MHGU_HOME>/Saves
out = "<g_save_dir>/save_0";                                          // 退化：槽 = <g_save_dir>/save_0
```

所以设了 `MHGU_SAVE_DIR=<配置>/Saves` 之后，游戏实际去挂 `<配置>/Saves/save_0`，
而存档明明在 `<配置>/Saves/` 下 —— 表现就是 **"There is no data to load"**。
日志证据：

```
[fs] mounted host directory /storage/Users/currentUser/Download/MHGU/Saves/save_0
```

**正确做法**：直读模式只设 `MHGU_HOME=<配置文件夹>`，让 `base_dir()`（OHOS 分支直接用
MHGU_HOME）推出 `<MHGU_HOME>/Saves`，槽位自然正确。

### 2. mods 属于配置文件夹，不是游戏文件夹

`mods_dir()` 的优先级是 `MHGU_MODS_DIR` → `<g_game_dir>/mods`（存在才用）→ `"mods"`（相对 cwd）。
直读时游戏目录是 `<配置>/date` 之类，若不显式指定，容易被 `<game>/mods` 抢走或在错误位置找。
所以直读模式显式 `setenv("MHGU_MODS_DIR", "<配置文件夹>/mods")`。

### 3. 一次性迁移

旧版本把 ini / Saves / mods / cheats 都放在沙箱（`MHGU_HOME=filesDir`）。切到直读后目标位置为空，
所以 core_start 会做一次"只补缺失"的迁移：

- `<配置>/mhgurecomp.ini` 缺失 → 从沙箱复制
- `<配置>/Saves` 里既没有 `system` 也没有 `save_0/system` → 从沙箱 `Saves/`、`save/` 复制
- `<配置>/mods`、`<配置>/cheats` 缺文件 → 从沙箱对应目录补齐

迁移永不覆盖玩家文件夹里已有的文件，所以不会把新数据冲掉。
