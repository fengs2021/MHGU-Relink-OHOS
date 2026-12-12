# OHOS 版 libmhgugame.so 的正确编译方法

> 2026-12-11 实测。写入原因：用错工具链导致安装后闪退，且产物特征与运行正常的原始库完全不同。

## 一句话

OHOS 的游戏代码库必须用 **OHOS SDK 的 clang（15.0.4）** 编译，target 是 `aarch64-linux-ohos`，
链接 **`libmhgucore.so`**。仓库自带的 `tools/build_game.py` 是 **Android** 构建器，直接用它出的库
在鸿蒙上一加载就闪退。

## 症状对照（2026-12-11 实测）

| | 编译器 | NEEDED | 结果 |
| --- | --- | --- | --- |
| 原始库（正常） | OHOS (dev) clang 15.0.4 | `libmhgucore.so`, `libc.so` | 正常运行 |
| 用 build_game.py 默认（Android NDK clang 18.0.1） | Android 18.0.1 | `libmain.so`, `libm.so`, `libdl.so`, `libc.so` | **安装后闪退** |

鸿蒙上没有 `libmain.so` / `libm.so` / `libdl.so`，dlopen 失败即闪退。
这跟优化级别无关：先试过 `-O1` 也闪退，因为根因是工具链而不是优化。

## 怎么编译

`build_game.py` 已加 `--ohos <SDK native 目录>`（改动见下）。完整命令：

```bash
GAME=/path/to/MHGU            # 含 exefs/ 与 romfs/ 的目录
SDK=/root/ohos-hms/sdk-hms-*/26.0.0/native

TMPDIR=/root/build/tmp python3 /root/build/relink/tools/build_game.py "$GAME" --ohos "$SDK" --jobs 12
cp "$GAME/libmhgugame.so" /root/build/mhgu-ohos/libmhgugame.so
bash scripts/mhgu-build.sh --ship
```

`TMPDIR` 指向 ext4：`/tmp` 是 12G 的 tmpfs，占满后脚本会报
`at least 3 GB of free disk space are needed`。

耗时约 7 分钟（12 线程，391 个 C 文件）。产物 `libmhgugame.id` 必须与 APK/HAP 期望的一致（本项目 `4dbb66b724c00bf3`）。

## 必须核对的三项特征

```bash
SB=$SDK/llvm/bin
$SB/llvm-readelf -p .comment libmhgugame.so | head -3   # 必须是 OHOS (dev) clang version 15.0.4
$SB/llvm-readelf -dW libmhgugame.so | grep NEEDED      # 只能是 libmhgucore.so 和 libc.so
ls -la libmhgugame.so                                  # 量级约 120–130 MB
```

导入符号检查（可选项，确认运行时能解析）：

```bash
$SB/llvm-nm -D --undefined-only libmhgugame.so | awk '{print $2}' | sed 's/@.*//' | sort -u > /tmp/u.txt
$SB/llvm-nm -D --defined-only /root/build/mhgu-ohos/libmhgucore.so | awk '{print $3}' | sort -u > /tmp/d.txt
comm -23 /tmp/u.txt /tmp/d.txt
```

正常只剩三个异常处理弱引用：`__at_fini`、`__deregister_frame_info`、`__register_frame_info`
（原始库同样未解析，`-Wl,--allow-shlib-undefined` 放行，不影响运行）。

## build_game.py 的改动（--ohos）

1. 新增 `--ohos <SDK native 目录>` 参数。
2. 给了 `--ohos` 时：clang 取 `$SDK/llvm/bin/clang`，target 用 `--target=aarch64-linux-ohos`，
   CFLAGS 追加 `--sysroot=$SDK/sysroot`。
3. 链接阶段：不再生成并链接 Android 用的空壳 `libmain.so`，改为 `-L$MHGU_CORE_DIR -lmhgucore`
   （`MHGU_CORE_DIR` 默认 `/root/build/mhgu-ohos`）。只取它的 NEEDED 记录，符号由运行时加载。
4. 不给 `--ohos` 时行为与原来完全一致（Android）。

## 与绝对回避问题的关系（重要）

2026-12-11 用 OHOS 工具链重编后安装：App 正常启动（不再闪退），**但绝对回避「只播 1 帧」的问题依旧**。
因此该问题**不在游戏代码库**，而在 core（`libmhgucore.so`）一侧。已排除的因素：

- 触发链路：`do 4000:0001 param 64 from 004ea670` 与 PC 参照完全一致
- 方向参数：`param 64` = d-pad 下方向位，与 PC 一致
- 命令表：`no table (9999)` 与 PC 一致
- 时间步长：`step 1.0000`（正常一帧）
- 游戏代码库：原始库与新编 OHOS 库行为相同

剩余线索：`is 4000:001` 与 `set 0001:000 from 004b6eb8` 发生在同一毫秒（PC 上相隔 8 个事件），
即动作被立即判定结束，需要继续查 core 里动作更新与判定链路。

## 回退

原始库备份：`/root/build/mhgu-ohos/libmhgugame.so.bak-before-ohos-rebuild`
（本文件写作时，装机版用的已是用 OHOS 工具链重编的库）。

## 正式版 / 测试版双包编译流程（2026-12-12 定稿）

两个包共存：正式版 `com.mhgu.relink.ohos`（桌面 MHGU OM，无测试模式）+ 测试版
`com.mhgu.relink.ohos.test`（桌面 MHGU Test，带自动测试循环）。构建系统保证各自
的二进制自动正确，不需要手工改任何文件。

### 正式版

```bash
cd /mnt/d/Users/liqih/Documents/deepseek-harness/default-workspace
bash scripts/mhgu-build.sh
# 产物 build/mhgu/ohos-port/MHGU-Recomp-OHOS-unsigned.hap（bundleName .ohos）
```

mhgu-build 内部自动给 relink_core_sync.sh 传 `MHGU_NO_TESTMODE=1`：core_entry.cpp
的 test mode 块（#ifndef MHGU_NO_TESTMODE 包裹）被编译剔除——正常版二进制里没有
测试模式逻辑，沙箱里放任何 control.txt 都不会触发自动进任务。

### 测试版

```bash
MHGU_HAP_TEST=1 bash /root/build/mhgu-ohos/build_hap_fast.sh
# 产物 build/mhgu/ohos-port/MHGU-Recomp-OHOS-test-unsigned.hap（bundleName .test）
```

build_hap_fast 的 test 分支自动完成三件事：
1. `MHGU_NO_TESTMODE=0` 重编 core（测试模式回来）；
2. 把新编的 libmhgucore.so 复制进打包树（**必须**——否则打进的是上次 normal 构建的
   旧库，测试版里没有测试模式）；
3. sed bundleName（...test）与桌面名（MHGU Test）。

### 签名（HapSign）

HapSign 按 --serial 对应设备**最近安装应用的调试授权**选 bundle，不看输入 hap 内容
（--bundle-name 也覆盖不了）。因此签哪个 bundle，就先在手机上 install 对应 bundle 的
任意有效 signed 包激活授权，然后再签。

- Wi-Fi serial：`192.168.2.247:45957`；USB serial：`5XM0226714007611`。
- 驱动脚本一律用**正斜杠**路径（反斜杠会被上层工具链吃掉）。
- 产物：`C:/Users/<user>/AppData/Local/HapSign/signed_haps/<输入名>_signed.hap`，
  该目录只保留最新一份——**签完立刻复制走**。

### 装机与配置

- `hdc -t <serial> install -r <signed.hap>`。
- 正常包装完删除 `files/control.txt`（纯游玩）。
- 测试包写入**非空** `files/control.txt`（0 字节也触发 test mode 的坑已用 st_size>0
  防住，但习惯上写一行内容）。

### 包内验证（交付前）

```python
import zipfile, re
z = zipfile.ZipFile('<hap>')
d = z.read('module.json').decode()
print(set(re.findall(r'com\.mhgu\.relink[.a-z]*', d)))   # bundleName
lib = z.read('libs/arm64-v8a/libmhgucore.so')
print(lib.count(b'test mode: control='))                   # 测试版应 >=1，正式版应 0
```

对 hap 的二进制 grep 不可靠（zip 压缩数据），一律走 zipfile 解析。
