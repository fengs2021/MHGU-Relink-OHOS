# HarmonyOS 移植踩过的两个硬坑（含证据与判定方法）

移植 MHGU Relink 到 HarmonyOS NEXT 的过程中，有两个 bug 的现象都"看起来像渲染坏了"，实际根因完全不在渲染链路里。
记下来，这两条在别的 OHOS 原生移植（模拟器/引擎/播放器）上同样会出现。

---

## 坑 1：picker 选的文件夹，ArkTS 能读，native 一定读不了

### 现象
- 首页选择游戏文件夹后一切正常（ArkTS `fs.accessSync(dir + '/exefs/main')` 通过，UI 显示"已就绪"）。
- 点开始 → 游戏进程启动、Vulkan 初始化完成、swapchain 也建好了，然后：

```
[loader] fopen failed: /storage/Users/currentUser/HO_DATA_EXT_MISC/MHGU/date/exefs/main errno=1 (Operation not permitted)
FATAL: cannot load /storage/Users/currentUser/HO_DATA_EXT_MISC/MHGU/date/exefs/main
[exit] code 20 (a crash in the port's own code)
```

用户看到的是"点开始就闪退"。重装 HAP 之后必现，重装之前偶发（授权还在时能跑）。

### 根因
Picker（`DocumentViewPicker`）返回的是 **file service 的虚拟路径** `/storage/Users/currentUser/...`。
ArkTS 的文件 API 带着 URI 授权走 file service，所以能读；**native 的 `open()/fopen()` 是直接打到
POSIX 层的，对该路径一律 EPERM**（真实数据在 `/data/service/el2/.../files/...` 之类的位置，应用没有
权限，路径本身也不是真实路径）。

`fileShare.persistPermission()` + `ohos.permission.FILE_ACCESS_PERSIST` 保住的是 **URI 授权**，
让 ArkTS 下次不用重新弹窗，**并不会给 native 打开 POSIX 路径的权限**。所以"授权持久化"这条
对 native 文件访问是无效的，别指望它。

### 判定方法
在 native 侧加一个最小探针（NAPI 方法），只做 `fopen(<dir>/exefs/main, "rb")` 并返回 0 / -errno：

```c
// core_entry.cpp
int core_probe(const char *dir) {
    char p[1200]; snprintf(p, sizeof p, "%s/exefs/main", dir);
    FILE *f = fopen(p, "rb");
    if (!f) return -errno;
    fclose(f);
    return 0;
}
```

UI 层的 `fs.accessSync` 通过、而探针返回 `-1`，就是本坑。**用探针的结论决定运行目录，不要用 ArkTS 的判断。**

### 正确做法
1. picker 目录只当 **导入源**：ArkTS 逐文件复制到应用沙箱（`context.filesDir/game`），用 fd 复制
   （`fs.copyFileSync(srcFd, dstFd)`），不经过 native。
2. 运行时只从沙箱读（native pread）。
3. 复制要**增量**：目标文件存在且 size 相同就跳过，重选/升级只补差量。
4. 复制要**分批让出 UI 线程**（每 N 个文件 `await setTimeout(…, 1)`），
   否则 3.5 万条目 / 12 GB 的同步复制会把 UI 线程钉住，系统直接判 ANR 杀掉。

配套的数字（MHGU 实测）：exefs 约 25 MB + romfs 约 12.9 GB；沙箱内 romfs 全量 walk 5 秒左右，
加上目录索引缓存后可降到 ~1 秒。

---

## 坑 2：XComponent 的 `opacity(0)` 会让画面永远上不了屏

### 现象
- 游戏真的在跑：`mhgu.log` 里 `[frame] N presented` 稳定增长（33500 帧）、无 FATAL、无 acquire 失败。
- `snapshot_display` 抓屏是**纯黑**，连运行时自己的 ImGui 覆盖层（设置菜单、触摸控件）也看不到。
- 一切日志都正常，看起来像"渲染出黑图"。

### 根因
首页为了让 XComponent 不露出来，写了：

```ts
XComponent({ id: 'mhguSurface', type: XComponentType.SURFACE, controller: this.xc })
  .width('100%').height('100%')
  .opacity(this.inGame ? 1 : 0)      // ← 这行
```

`opacity(0)` 时 XComponent 被摘出合成树。**但它绑定的 OHNativeWindow 仍然活着**：
native 侧照样 `vkCreateSurfaceOHOS`、照样 acquire/present 成功、`vkQueuePresentKHR` 全返回
`VK_SUCCESS`，帧被投进一个不参与合成的 layer —— 于是"渲染成功、屏幕全黑"。
之后把 opacity 切到 1，也不会自动把已提交的 buffer 重新挂回合成树。

### 判定方法
两个正交的证据，够定位到底在哪一层坏：

1. **回读**：运行时内建截图（读回 swapchain image 存 PNG）。
   PNG 有画面而屏幕黑 → present/合成层的问题；PNG 也黑 → 真的是渲染输出黑。
   本移植的触发方式：`control.txt` 里写 `shot <name>`（`MHGU_CONTROL` 通道），或 `MHGU_SHOT_AT=<帧号>`。
2. **清屏探针**：在 present 之前用 `vkCmdClearColorImage` 把整幅 window image 清成品红。
   屏幕变品红 → 合成链路通，问题在画面内容；屏幕仍黑 → 合成/绑定层。
   （本移植实现为 control 命令 `fill 1` / `fill 0`，见 `runtime/nvn/vulkan/device.c` 的 frame_end。）

### 正确做法
**XComponent 的 opacity 保持 1**，首页要遮它就在上层盖不透明的 ArkUI 容器（本移植的启动页
自带 `#2A1912` 背景，天然盖住底层的黑 surface）。这比任何"先 0 后 1"的技巧都可靠。

---

## 附：这两条之外的第三个坑（顺手记）

重装 HAP 后 native 打不开旧路径时，UI 会因为"探测失败"要求重新选文件夹，用户感觉"每次打开都要重新导入"。
实际根因往往不是授权丢了，而是**探测函数在 native 模块尚未加载时被调用**（NAPI 返回 -1），
于是永远判失败。探针实现里要先确保 native library / core 已加载，再判文件。

## 坑 3：activatePermission 同一 URI 拆两条 policy 会 EPERM

fileShare.activatePermission 批量授权时，同一个 URI 只能出现一条 policy，读写要用位或组合：

- 错误写法（两条同 URI，一条 READ 一条 WRITE）→ 每次 activate 都返回 Operation not permitted，
  会话授权起不来，listFileSync/statSync 全灭，同步变空操作（new=0 skip=0）。
- 正确写法：一条 policy，operationMode 用 READ_MODE | WRITE_MODE 位或组合（华为文档明确支持）。

实测症状链：persistPermission ok 之后 activate 依然 EPERM → 同步 no-op → 看起来"导入没反应"。
另外注意文件服务的预热特性：刚激活后第一次遍历可能只看到少量条目（进度条出现 8944/4 的计数
倒挂），延迟 2 秒重激活再遍历一次即可。

## 坑 4：TaskPool worker 里 statSync 虚拟路径下的文件全部 EPERM（列目录却可以）

把镜像同步搬进 TaskPool 后发现 worker 里 statSync/openSync 对授权文件夹下的文件一律 EPERM
（目录却能 list），现象是每次导入 new=0 skip=0。两条路：

1. 回主线程跑：但大文件会触发看门狗 THREAD_BLOCK_6S（见坑 1 同类问题），不可取。
2. 全部文件操作改走 openSync(文件夹URI + '/子路径') 拿 fd（华为官方 uri->fd 模式），用 fd 读、
   fd 对 fd copyFileSync，完全绕开路径层。方案 2 已实测可行（HP-Overlay 的字体就是这样进的沙箱）。

镜像删除的连带坑：worker 里 statSync 失败会被当成"配置侧已删除该文件"，镜像删除就会把沙箱里
还有的 mod 全部清掉。规则：镜像删除只依据配置侧的目录列表（listFileSync 成功才动手），列表失败
的层级一律跳过不动；mods/load_order.txt 永远进镜像保护名单（配置文件夹没有它时删掉它会让全部
mod 静默变开启）。

## 坑 5（最关键）：重新安装会清掉 picker 的持久授权 → 同步永远是 0

现象链条：用户选好配置文件夹 → 导入成功 → 之后「关闭应用再打开直接导入就只有 0」，
重选一次配置文件夹又正常。之前怀疑过激活姿势、线程、URI 形式，全部猜错。

用探针 App（tools/ohos-fileprobe，见 docs/fileprobe.md）实测结论：

| 场景 | checkPersistentPermission | activatePermission | listFileSync(path) |
|---|---|---|---|
| 选完目录后强杀进程再启动（不重装） | [true] | ok | 69 项，正常 |
| hdc install -r 覆盖安装后 | [false] | 13900001 Operation not permitted | 失败 |

即：持久授权能跨进程重启，但会被重新安装清掉（系统行为，随包数据一并清除）。
开发期每推一版 HAP 就重装一次，授权随之失效，所以每次都要重选——不是代码 bug。

正确做法：
1. 启动/导入前用 fileShare.checkPersistentPermission([{uri, READ|WRITE}]) 自检，
   返回 false 就说明必须重选，别去猜为什么 activate 报 EPERM。
2. 导入按钮检测到授权失效时直接拉起 picker 续期（一次点击），续期后继续导入，
   而不是跑一遍空同步让用户看到 0。
3. 少重装：权限相关的实验放探针 App 里做。

配套结论（同一次实测）：有活授权时 path 形式可用（list/open/write/copyDir 全部成功），
URI 形式对某些目录反而失败；所以文件操作要 path 优先、URI 兜底，两种形式都试。
