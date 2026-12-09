# HAP 签名：用 HapSign 替代 HoKit（2026-12-09 实测可用）

## 为什么换

- HoKit 2.0.x 主动封了 CDP（app.asar 里有 `remote-debugging-port` guard），无法用 cdp.mjs 驱动。
- HoKit 1.8.10（带 CDP）在本机启动即退：`0x80000003`，换独立 user-data-dir / WMI / no-sandbox 都无效。
- DevEco Studio 已装但还没登录生成证书。

## 方案：guantw/HapSign（MIT，非官方 CLI）

原理：受控浏览器登录华为账号 → tempToken → 调华为云签名 API 现场生成 .cer/.p7b（按设备 UDID）
→ 调官方 `hap-sign-tool.jar` 签名 → hdc 装机。

部署（本机已就绪）：
- CLI：`D:\Users\liqih\Downloads\HapSign-CLI-ExternalToolchain-v0.2.0-rc.2-windows-x64\HapSign-CLI-ExternalToolchain\hapsign-cli.exe`
- 工具链：CLI 自动找到 DevEco Studio 的 `sdk/default/openharmony/toolchains/lib/hap-sign-tool.jar`、hdc、jbr/java/keytool（`doctor --json` 全绿）。
- 登录态：`%LOCALAPPDATA%\HapSign\signing_files\.token_cache.json`（DPAPI 加密，过期后重新登录）。

一次性登录：用 pwsh 7 跑 `hapsign-auth.ps1`（Edge 打开华为登录页，登录后回调写缓存）。

日常一键：`bash scripts/hapsign-build-sign-install.sh`（校验 unsigned core → 签名 → 校验 → hdc 装机）。

## 关键前提（极易踩）

`build_hap.sh` 只**链接已有 .o**，不重新编译 runtime 源码。改了 `runtime/touch.cpp` 等文件后必须先
`bash ohos/scripts/recompile-touch.sh`（显式重编 + relink），否则代码永远进不了 HAP。
2026-12-09 的组合键“改了没生效”根因就是 `runtime_touch.o` 停留在 12-08。

## 已验证

- 22:37 登录 → 22:38 拿到 Cert ID 2101808434612595584、设备 2056100728547629952，签名成功。
- 签后 core 含 `combo fallback active` 标记，hdc install 成功。
