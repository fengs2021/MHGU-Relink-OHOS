# OHOS 文件访问能力探针（tools/ohos-fileprobe）

改一次主程序要编 158MB 的 HAP（约 4 分钟），查文件权限问题不值得。所以做了一个**独立的小探针 App**
（纯 ArkTS，无 native 库，**116 KB**，构建 5 秒级），用来快速试各种文件访问方案，定下来再合并回主项目。

## 位置与构建

| 项 | 路径 |
|---|---|
| 源码 | `tools/ohos-fileprobe/`（bundleName `com.mhgu.fileprobe`） |
| 构建 | `bash /root/build/probe-build.sh` → `hap-build/fileprobe-unsigned.hap` |
| 签名 | `node tools/hokit-asar/cdp.mjs tools/hokit-asar/resign-expr-fileprobe.js` |
| 装机 | `hdc -t <ip>:45957 install -r hap-build/fileprobe-signed.hap` |

HAP 里带了三个权限：`FILE_ACCESS_PERSIST` + 两个受限权限 `READ_WRITE_DOWNLOAD_DIRECTORY`、
`READ_WRITE_DOCUMENTS_DIRECTORY`（用来验证 ACL 能不能拿到）。

## 怎么用

1. 启动即自动跑「权限 + 路径矩阵」，结果写到沙箱 `files/probe-report.txt`（可 `hdc file recv -b` 拉）。
2. 点页面顶部大按钮 → 拉起系统选择器 → 选一个目录 → 自动做**主线程 vs TaskPool Worker 对照矩阵**：
   列目录、stat、按 uri/path 读写文件、mkdir、copyDir，两种形式各跑一遍。
3. 报告同时写入所选目录的 `probe-report.txt`。

### 无人值守驱动（我用的）

`uitest dumpLayout -p /data/local/tmp/l.json` 拿到控件 `bounds`（单位就是**像素**），再
`uitest uiInput click <x> <y>` 点中心。选择器里：点行进入目录、右上角 ✓ 确认当前目录、左上角 ✕ 取消。

## 实测结论（2026-12-09，HUAWEI / HarmonyOS NEXT，API 26）

| 探测项 | 结果 |
|---|---|
| 受限权限（DOWNLOAD/DOCUMENTS 目录） | `authResults=[2,2]` → **未授予**（签名 profile 无 ACL，HoKit 自动签名不会带） |
| `/storage/media/100/local/files/Docs/...` 物理路径 | access/list/stat 全 false → **应用完全不可达** |
| `/storage/emulated/0/...` | 同上，不可达 |
| 虚拟路径 `/storage/Users/currentUser/...` | access=true、statSync=isDir 正常，但 listFileSync 返回失败 |
| 选定 Download 后（uri vs path） | **uri 形式全部失败；path 形式全部可用**（list 67 项、写文件成功） |
| 主线程 vs TaskPool Worker | 两种形式表现**完全一致** → Worker 不是问题根源 |

### 由此得到的规则

1. **物理路径路线不可行**（需要 ACL 受限权限，自动签名拿不到）。PPSSPP 的鸿蒙移植
   （`xingwanli/ppsspp-harmonyos`）也是同样结论：它最后把 ROM 直接放进应用沙箱
   （README 里 `hdc file send .../files/`），并不读用户目录。
2. 选定目录后 **path 形式可能可用**（Download 就是这样），而某些目录（`HO_DATA_EXT_MISC` 这类
   应用外置区）path 不可用、只有 uri 形式能用。所以**两种形式都要试**，并记录各自结果。
3. 系统选择器对某些目录会直接拒绝授权（弹「当前目录不允许被授权」），例如
   `HO_DATA_EXT_MISC/MHGU` 在选择器里就不可被选中——这类目录只能靠之前已经拿到的持久授权继续用。
