# MHGU-Relink OHOS 统一构建

## 一条命令

    bash scripts/mhgu-build.sh                       编译+验证+打 unsigned HAP
    bash scripts/mhgu-build.sh --check-only          只编译验证，不打 HAP
    bash scripts/mhgu-build.sh --absent ART-DIAG     验证 core 里已删掉诊断串
    bash scripts/mhgu-build.sh --expect some_marker  验证 core 里含新特征串
    bash scripts/mhgu-build.sh --ship --name vNN     签名+装机（设备须在线）

脚本位置：工作区 scripts/mhgu-build.sh（Windows: D:\Users\liqih\Documents\deepseek-harness\default-workspace\scripts\mhgu-build.sh）。

## 为什么要有统一入口

/root/build/mhgu-ohos/ 下有 80+ 个历史构建脚本（rebuild-*/build_*/fix_*/stage_*...），重复且互相矛盾。多次"改了没生效"的根因都是踩了这几个坑：

1. rsync 时序：rebuild-safe.sh 里的 rsync 只在跑它时同步一次。改了源码后如果直接 stage+build_hap（没重跑它），core 里还是旧代码。
2. native-bridge 不在 runtime/：手柄/NAPI 桥接（ohos/native-bridge/{core_entry,ohos_gamepad,ohos_inputmethod}.cpp）不在 rebuild-safe.sh 的编译范围，构建副本在 /root/build/mhgu-ohos/*.cpp，.o 从没被那些 runtime 脚本重编过（扳机卡死修了好几轮才定位到）。
3. 退出码陷阱：rebuild-safe.sh 用 set +u，最后一条 grep 无匹配返回 1；relink_core_sync.sh 用 set +e。用 || fail 包装会误报失败。
4. 特征值验证缺失：HAP 时间戳/md5 是新，但里面的 .so 可能是旧的。必须验证 core 的符号/undefined/特征串。

统一脚本把四步固化：sync（runtime + bridge）→ compile（runtime + bridge）→ verify → package，任一步失败即停。

## 验证项（5/7 步）

- 所有 .o 时间戳 >= 对应源码（防止"源码改了没重编"）
- core 的可疑 undefined 符号为 0
- undefined 集合与 undefined-baseline.txt 对比无新增
- --expect 指定的特征串存在 / --absent 指定的特征串不存在

## 装机/签名

--ship --name X 会：pwsh 7 跑 hapsign-sign.ps1（HapSign CLI 需要设备在线）→ 复制为 hap-build/X-signed.hap → hdc install + 启动。MHGU_DEVICE 可覆盖设备地址。

## 相关文档

docs/upstream-sync-0.22.0.zh.md §12-14：上游同步、写跟踪、构建 rsync 教训、扳机键 GameControllerKit 根因。


## 历史脚本清理（2026-12-11）

/root/build/mhgu-ohos/ 下原 95 个 .sh，经依赖闭包确认只有 5 个仍被使用：
rebuild-safe.sh、relink_core_sync.sh、stage_split2.sh、build_hap_fast.sh、link_ohmodules.sh。

其余 90 个历史脚本已移入 /root/build/mhgu-ohos/archive-scripts-20261211/（可恢复，未永久删除），
保留清单记在该目录 README-KEEP.txt。清理后已用 mhgu-build.sh --check-only 验证构建链正常。


## 静态审查修复（2026-12-11，commit 6a6f69d）

用户要求「确定有问题的代码都改掉」，两个只读审查 agent（死代码 + 逻辑 bug）确认并修复 10 处：

逻辑 bug 5 处（clang static analyzer 确认）：
- prompts.c add_version() 在检查 tex_data() 返回值前读了未初始化的 w/h/fmt
- cheats.c load_file() malloc 未检查、ftell=-1 导致 fread 巨大长度
- dispatch.c 崩溃日志越界读 c->r[16]/[17]（数组只有 16 项）
- log.c rt_logf() 自旋锁超时后可能释放别人的锁
- host_input.c LT/RT 恢复 3000/6000 滞回（之前的修复误删了）

死代码/残留 5 处：input_view.h 无定义的 art_edge 声明、rt.h 重复声明、
host_input.c/config.h 过时注释（镜像/六格栏）。

一只残留未动：touch_art_axes 链（art 触屏禁用后恒 0，属冗余非 bug，保留以便将来恢复功能）。
