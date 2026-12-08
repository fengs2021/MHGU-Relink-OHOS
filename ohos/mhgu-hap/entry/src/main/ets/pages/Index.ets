import { common } from '@kit.AbilityKit';
import { picker, fileIo as fs, fileUri, fileShare } from '@kit.CoreFileKit';
import { hilog } from '@kit.PerformanceAnalysisKit';
import { preferences } from '@kit.ArkData';
import pasteboard from '@ohos.pasteboard';
import mhguMod from 'libmhgu.so';

class MhguSurfaceController extends XComponentController {
  private native: MhguNative | null = null;
  private owner: Index | null = null;
  bindNative(n: MhguNative, owner: Index): void { this.native = n; this.owner = owner; }
  onSurfaceCreated(surfaceId: string): void {
    hilog.info(0x4D4755, 'MHGU', 'surface created %{public}s', surfaceId);
  }
  onSurfaceChanged(surfaceId: string, rect: SurfaceRect): void {
    const w: number = Math.round(rect.surfaceWidth);
    const h: number = Math.round(rect.surfaceHeight);
    hilog.info(0x4D4755, 'MHGU', 'surface changed %{public}s %{public}d x %{public}d', surfaceId, w, h);
    if (this.owner) this.owner.onSurfaceReady(surfaceId, w, h);
    if (this.native && w > 0 && h > 0) {
      try { const rc: number = this.native.setSurface(surfaceId, w, h);
        hilog.info(0x4D4755, 'MHGU', 'setSurface rc=%{public}d', rc);
      } catch (e) { hilog.error(0x4D4755, 'MHGU', 'setSurface err %{public}s', JSON.stringify(e)); }
    }
  }
  onSurfaceDestroyed(surfaceId: string): void {
    hilog.info(0x4D4755, 'MHGU', 'surface destroyed %{public}s', surfaceId);
  }
}

interface MhguNative {
  start: (filesDir: string, gameDir: string, surfaceId?: string, width?: number, height?: number, configDir?: string) => string;
  isStarted: () => boolean;
  setSurface: (surfaceId: string, width: number, height: number) => number;
  setTouch: (action: number, nx: number, ny: number, id: number) => number;
  gamepad: (action: number, idx: number, val: number) => number;
  ime: (start: number) => number;
  toggleMenu: () => number;
  isTextInput: () => number;
  setEnv: (key: string, value: string) => number;
  textInput: (text: string, action: number) => number;
  cloud: (action: number, user: string, pass: string, path?: string) => number | string;
  getLog: (filesDir?: string) => string;
}

const PREF_KEY_GAME_DIR: string = 'mhgu_game_dir';
const PREF_KEY_SRC_URI: string = 'mhgu_src_uri';
const PREF_KEY_CONFIG_DIR: string = 'mhgu_config_dir';
const PREF_KEY_CONFIG_URI: string = 'mhgu_config_uri';

@Entry
@Component
struct Index {
  @State status: string = '未启动';
  @State logText: string = '';
  @State showLog: boolean = false;
  @State moduleType: string = '';
  private ctx: common.UIAbilityContext = getContext(this) as common.UIAbilityContext;
  private mhgu: MhguNative = mhguMod as MhguNative;
  @State surfaceReady: boolean = false;
  private xc: MhguSurfaceController = new MhguSurfaceController();

  @State surfaceId: string = '';
  @State surfaceW: number = 0;
  @State surfaceH: number = 0;
  // Component size in vp: TouchObject.x/y are vp, NOT the surface's px size.
  private viewW: number = 0;
  private viewH: number = 0;
  onSurfaceReady(sid: string, w: number, h: number): void {
    this.surfaceId = sid; this.surfaceW = w; this.surfaceH = h; this.surfaceReady = true;
  }

  // System Back must not leave the game (it used to drop straight to the launcher).
  // In game: typing -> delete a character; otherwise send ESC to close the game's
  // settings panel. Returning true consumes the press so the ability stays alive.
  onBackPress(): boolean {
    if (!this.inGame) {
      // On the home screens, go back to home instead of exiting.
      if (this.page !== 'home') { this.page = 'home'; return true; }
      return false;
    }
    try {
      // While typing, the system IME owns Back; let it handle the key.
      if (!this.textEntry) {
        this.mhgu.textInput('', 3);   // SDL ESC: closes the in-game settings
      }
    } catch (e) { this.uiLog('back key err: ' + this.err(e)); }
    return true;
  }

  aboutToAppear(): void {
    this.xc.bindNative(this.mhgu, this);
    this.uiLog('=== app start v63 ===');
    // Prepare the sandbox game folders (hdc pushes the game data in).
    try {
      const base: string = this.ctx.filesDir + '/game';
      for (const d of ['', '/exefs', '/romfs', '/romfs/nativeNX']) {
        const p: string = base + d;
        if (!fs.accessSync(p)) fs.mkdirSync(p);
      }
      this.gameDir = base;
      if (!this.configDir) this.configDir = this.ctx.filesDir;  // default: app sandbox
    } catch (e) { /* ignore */ }
    try {
      this.moduleType = 'module=' + (this.mhgu === undefined ? 'UNDEFINED' : typeof this.mhgu) +
        ' keys=' + (this.mhgu ? Object.keys(this.mhgu).join(',') : '-');
      this.status = this.moduleType;
    } catch (e) {
      this.status = '模块诊断失败: ' + this.err(e);
    }
    this.loadDir();
    // Poll the game's SWKBD state: when the game asks for text, show a native keyboard.
    this.textTimer = setInterval(() => {
      if (this.inGame && this.mhgu) {
        try {
          const active: number = this.mhgu.isTextInput();
          // Official system IME: native attaches/detaches the input method directly;
          // text arrives via native callbacks and is pushed into SDL (no ArkTS overlay).
          if (active === 1 && !this.textEntry) { this.textEntry = true; this.mhgu.ime(1); }
          else if (active === 0 && this.textEntry) { this.textEntry = false; this.mhgu.ime(0); }
          /* Gamepad (GameControllerKit) is initialized lazily and only well after the
             game is running: its early registration raced with guest JIT page setup
             and SIGILLed the loader (v119/v120/v123). 90 s in, the layout is stable. */
          if (this.inGame && !this.gamepadInited) {
            this.gamepadInited = true;
            setTimeout(() => {
              try {
                const rc: number = this.mhgu.gamepad(0, 0, 0);
                this.uiLog('gamepad lazy init rc=' + rc.toString());
              } catch (e9) { this.uiLog('gamepad init err: ' + this.err(e9)); }
            }, 90000);
          }
        } catch (e) { /* ignore */ }
      }
    }, 200);
  }

  async loadDir(): Promise<void> {
    this.filesDir = this.ctx.filesDir;
    this.gameDir = this.filesDir + '/game';
    try {
      const pref = await preferences.getPreferences(this.ctx, 'mhgu_settings');
      const saved: string = await pref.get(PREF_KEY_GAME_DIR, '') as string;
      if (saved.length > 0) this.sourceDir = saved;
      const savedCfg: string = await pref.get(PREF_KEY_CONFIG_DIR, '') as string;
      if (savedCfg.length > 0) this.configDir = savedCfg;
      const savedCfgUri: string = await pref.get(PREF_KEY_CONFIG_URI, '') as string;
      if (savedCfgUri.length > 0) {
        this.configUri = savedCfgUri;
        try {
          const cp: fileShare.PolicyInfo[] = [{ uri: savedCfgUri, operationMode: fileShare.OperationMode.READ_MODE }];
          await fileShare.activatePermission(cp);
        } catch (e3) { /* ignore */ }
      }
      const savedUri: string = await pref.get(PREF_KEY_SRC_URI, '') as string;
      if (savedUri.length > 0) {
        this.srcUri = savedUri;
        try {
          const policies: fileShare.PolicyInfo[] = [
            { uri: savedUri, operationMode: fileShare.OperationMode.READ_MODE }
          ];
          await fileShare.activatePermission(policies);
        } catch (e2) { hilog.warn(0x4D4755, 'MHGU', 'activatePermission failed'); }
      }
    } catch (e) { /* ignore */ }
    this.checkDir();
    /* Authorisation probe: reinstalling the HAP clears persisted grants, so the saved
       folder may exist on disk yet be unreadable (native fopen would get EPERM and the
       game would die with "cannot load exefs/main"). Mirror that check here. */
    if (this.sourceDir && !this.dirValid) {
      try {
        const f = fs.openSync(this.sourceDir + '/exefs/main', fs.OpenMode.READ_ONLY);
        fs.closeSync(f);
        this.dirValid = true;
      } catch (e4) {
        // Sandbox copy is authoritative; only nag when neither source nor sandbox works.
        let sandboxOk = false;
        try { sandboxOk = !!fs.accessSync(this.gameDir + '/exefs/main'); } catch (e5) { /* no copy */ }
        if (!sandboxOk) this.status = '数据文件夹授权已失效，请重新选择';
      }
    }
  }

  @State filesDir: string = '';
  @State gameDir: string = '';
  @State srcDir: string = '';
  @State srcUri: string = '';
  @State sourceDir: string = '';
  @State configDir: string = '';
  @State configUri: string = '';
  @State copyPct: number = 0;
  @State dirValid: boolean = false;
  @State inGame: boolean = false;
  @State page: string = 'home';  // home | saves | cloud
  @State saveSlot: string = '';
  @State saveInfo: string = '';
  @State webdavUser: string = '';
  @State cloudInfo: string = '';
  @State cloudPass: string = '';
  @State noAudio: boolean = false;
  @State textEntry: boolean = false;
  @State typedName: string = '';
  private textTimer: number = -1;
  private textInputController: TextInputController = new TextInputController();
  @State hasRomfs: boolean = false;
  private gamepadInited: boolean = false;

  private checkDir(): void {
    this.filesDir = this.ctx.filesDir;
    // Check the sandbox copy first: that is what the game actually reads. If it is
    // complete the game starts with no picker grant at all (no re-picking after a
    // reinstall). Only fall back to the picked folder when the sandbox is empty.
    let d: string = this.gameDir || '';
    let ok = false;
    try { ok = !!fs.accessSync(d + '/exefs/main'); } catch (e) { ok = false; }
    if (!ok) {
      d = this.sourceDir || '';
      try { ok = !!fs.accessSync(d + '/exefs/main'); } catch (e) { ok = false; }
    }
    this.dirValid = ok;
    try { this.hasRomfs = !!fs.accessSync(d + '/romfs'); }
    catch (e) { this.hasRomfs = false; }
  }

  private async pickConfigDir(): Promise<void> {
    try {
      const options = new picker.DocumentSelectOptions();
      options.maxSelectNumber = 1;
      options.selectMode = picker.DocumentSelectMode.FOLDER;
      const uris = await new picker.DocumentViewPicker(this.ctx).select(options);
      if (uris.length === 0) { this.status = '已取消'; return; }
      this.configUri = uris[0];
      let mapped: string = '';
      try { mapped = new fileUri.FileUri(uris[0]).path; } catch (e0) { /* ignore */ }
      this.configDir = mapped;
      // persist read/write grant (runtime writes saves + config here)
      try {
        const policies: fileShare.PolicyInfo[] = [
          { uri: uris[0], operationMode: fileShare.OperationMode.WRITE_MODE }
        ];
        await fileShare.persistPermission(policies);
        this.uiLog('config persistPermission ok: ' + mapped);
      } catch (e) { this.uiLog('config persist failed: ' + this.err(e)); }
      const pref = await preferences.getPreferences(this.ctx, 'mhgu_settings');
      await pref.put(PREF_KEY_CONFIG_DIR, mapped);
      await pref.put(PREF_KEY_CONFIG_URI, uris[0]);
      await pref.flush();
      this.status = '配置文件夹: ' + mapped;
    } catch (e) { this.status = '配置夹选择失败: ' + this.err(e); }
  }

  private async pickGameDir(): Promise<void> {
    try {
      const options = new picker.DocumentSelectOptions();
      options.maxSelectNumber = 1;
      options.selectMode = picker.DocumentSelectMode.FOLDER;
      const uris = await new picker.DocumentViewPicker(this.ctx).select(options);
      this.uiLog('picker returned n=' + uris.length.toString() + ' uri=' + (uris.length > 0 ? uris[0] : '(none)'));
      if (uris.length === 0) { this.status = '已取消'; return; }
      // The picker grants access to the URI, not to the mapped path: keep the URI for reading.
      this.srcUri = uris[0];
      let mapped: string = '';
      try { mapped = new fileUri.FileUri(uris[0]).path; } catch (e0) { this.uiLog('FileUri failed: ' + JSON.stringify(e0)); }
      this.sourceDir = mapped;
      this.gameDir = this.ctx.filesDir + '/game';
      this.uiLog('ready: source=' + this.sourceDir + ' dst=' + this.gameDir);
      // Copy the game files into the sandbox ONCE: the game then reads with plain
      // POSIX pread (fast: romfs ready in ~0.1 s), and no longer needs the picker
      // grant on later launches. Resumable: already-copied files are skipped.
      await this.importPart('exefs');
      await this.importPart('romfs');
      // Persist the grant so a later run needs no picking.
      try {
        const policies: fileShare.PolicyInfo[] = [
          { uri: uris[0], operationMode: fileShare.OperationMode.READ_MODE }
        ];
        await fileShare.persistPermission(policies);
        this.uiLog('persistPermission ok');
      } catch (e) {
        this.uiLog('persistPermission failed: ' + JSON.stringify(e));
      }
      const pref = await preferences.getPreferences(this.ctx, 'mhgu_settings');
      await pref.put(PREF_KEY_GAME_DIR, this.sourceDir);
      await pref.put(PREF_KEY_SRC_URI, uris[0]);
      await pref.flush();
    } catch (e) { this.status = '选择失败: ' + this.err(e); this.uiLog('pickGameDir failed: ' + this.err(e)); }
  }

  private removeTree(p: string): void {
    if (!fs.accessSync(p)) return;
    const st = fs.statSync(p);
    if (st.isDirectory()) {
      const names: string[] = fs.listFileSync(p);
      for (let i = 0; i < names.length; i++) this.removeTree(p + '/' + names[i]);
      fs.rmdirSync(p);
    } else {
      fs.unlinkSync(p);
    }
  }

  // Async + resumable: a 12 GB ROMFS copied synchronously triggers an ANR, so yield
  // to the UI thread every 100 entries and skip files already copied at the same size.
  private async copyTreeAsync(from: string, to: string, counter: number[]): Promise<void> {
    if (!fs.accessSync(to)) fs.mkdirSync(to);
    let names: string[] = [];
    try { names = fs.listFileSync(from); } catch (e) { return; }
    for (let i = 0; i < names.length; i++) {
      const f: string = from + '/' + names[i];
      const t: string = to + '/' + names[i];
      let st: fs.Stat | null = null;
      try { st = fs.statSync(f); } catch (e) { continue; }
      if (st === null) continue;
      if (st.isDirectory()) {
        await this.copyTreeAsync(f, t, counter);
      } else {
        let skip = false;
        try {
          const dt = fs.statSync(t);
          if (dt.size === st.size) skip = true;
        } catch (e2) { skip = false; }
        if (skip) { counter[1] = counter[1] + 1; }
        else {
          const sf = fs.openSync(f, fs.OpenMode.READ_ONLY);
          const df = fs.openSync(t, fs.OpenMode.READ_WRITE | fs.OpenMode.CREATE | fs.OpenMode.TRUNC);
          try {
            fs.copyFileSync(sf.fd, df.fd);
          } finally {
            fs.closeSync(sf);
            fs.closeSync(df);
          }
          counter[0] = counter[0] + 1;
        }
      }
      if ((i % 100) === 0) {
        this.status = '复制中… 新增 ' + counter[0].toString() + '，跳过 ' + counter[1].toString();
        await new Promise<void>((resolve) => setTimeout(() => resolve(), 1));
      }
    }
  }

  private async importPart(part: string): Promise<void> {
    // accessSync/statSync/listFileSync take a path, not a uri; the persisted grant covers the path.
    let src: string = this.sourceDir || this.srcDir;
    if (!src) { this.status = '请先选择游戏目录（需要重新选一次以取得访问授权）'; return; }
    this.uiLog('importPart start part=' + part + ' src=' + src);
    const dst: string = this.filesDir + '/game';
    const from: string = src.replace(/\/+$/, '') + '/' + part;
    const to: string = dst + '/' + part;
    this.status = '正在导入 ' + part + ' …';
    try {
      if (!fs.accessSync(dst)) fs.mkdirSync(dst);
      if (!fs.accessSync(from)) { this.status = '源目录里没有 ' + part; this.uiLog('src missing: ' + from); return; }
      this.uiLog('copying from ' + from);
      if (part === 'exefs') this.removeTree(to);  // romfs resumes instead of starting over
      const counter: number[] = [0, 0];
      await this.copyTreeAsync(from, to, counter);
      this.gameDir = dst;
      this.checkDir();
      this.status = part + ' 导入完成（新增 ' + counter[0].toString() + '，跳过 ' + counter[1].toString() + '）';
      this.uiLog(part + ' import done new=' + counter[0].toString() + ' skip=' + counter[1].toString());
      if (part === 'romfs' && this.dirValid) {
        this.status = 'romfs 导入完成，3 秒后自动开始游戏…';
        setTimeout(() => { this.startGame(); }, 3000);
      }
    } catch (e) {
      this.status = part + ' 导入失败: ' + this.err(e);
      this.uiLog(part + ' import failed: ' + this.err(e));
    }
  }

  private uiLog(msg: string): void {
    try {
      const p: string = this.ctx.filesDir + '/ui.log';
      const f = fs.openSync(p, fs.OpenMode.READ_WRITE | fs.OpenMode.CREATE | fs.OpenMode.APPEND);
      fs.writeSync(f.fd, msg + '\n');
      fs.closeSync(f);
    } catch (e) { /* ignore */ }
  }

  private err(e: object): string {
    const err = e as Error;
    return (err && err.message) ? err.message : JSON.stringify(e);
  }

  private onSurfaceChanged(rect: SurfaceRect): void {
    const w: number = Math.round(rect.surfaceWidth);
    const h: number = Math.round(rect.surfaceHeight);
    if (w <= 0 || h <= 0) return;
    try {
      const sid: string = this.xc.getXComponentSurfaceId();
      const rc: number = this.mhgu.setSurface(sid, w, h);
      this.surfaceReady = (rc === 0);
      this.status = 'surface ' + w + 'x' + h + ' -> ' + rc.toString();
      hilog.info(0x4D4755, 'MHGU', 'setSurface %{public}s %{public}dx%{public}d rc=%{public}d', sid, w, h, rc);
    } catch (e) {
      this.status = 'setSurface 异常: ' + this.err(e);
    }
  }

  private start(): void {
    try {
      if (!this.mhgu) { this.status = '模块未加载: ' + this.moduleType; return; }
      if (!this.dirValid) { this.status = '请先选目录'; return; }
      // 主动取 surfaceId，不依赖 XComponentController 回调是否触发
      let sid: string = this.surfaceId;
      let sw: number = this.surfaceW || 1208;
      let sh: number = this.surfaceH || 680;
      try { const got: string = this.xc.getXComponentSurfaceId(); if (got && got.length > 0) sid = got; } catch (e) { /* ignore */ }
      // Sandbox copy only: direct read of the picked folder mounts the romfs through the
      // file service and the 35k-file directory walk takes minutes (user-confirmed stuck).
      // The sandbox copy is POSIX-fast (romfs image ready in 0.1 s with mods merged).
      let playDir: string = this.gameDir;
      try { if (!fs.accessSync(playDir + '/exefs/main')) playDir = this.sourceDir; } catch (e0) { playDir = this.sourceDir; }
      this.status = 'start with surface=' + (sid || '(empty)') + ' dir=' + playDir;
      // Diagnostic switches must be set before main() starts.
      try { this.mhgu.setEnv('MHGU_NO_AUDIO', this.noAudio ? '1' : '0'); } catch (eE) { /* ignore */ }
      const cfg: string = this.configDir || this.ctx.filesDir;
      const r: string = this.mhgu.start(this.filesDir, playDir, sid, sw, sh, cfg);
      this.status = 'start() -> ' + r;
      hilog.info(0x4D4755, 'MHGU', 'start: %{public}s', r);
    } catch (e) { this.status = '启动异常: ' + this.err(e); }
  }

  private exportLog(): void {
    try {
      if (!this.mhgu) { this.status = '模块未加载: ' + this.moduleType; return; }
      this.logText = this.mhgu.getLog(this.filesDir);
      this.showLog = true;
      if (this.logText.length > 0) {
        const data = pasteboard.createData(pasteboard.MIMETYPE_TEXT_PLAIN, this.logText);
        pasteboard.getSystemPasteboard().setData(data);
        this.status = '日志已复制 (' + this.logText.length + '字符)';
      } else { this.status = '日志为空(先启动)'; }
    } catch (e) { this.status = '读日志失败: ' + this.err(e); }
  }

  build() {
    Stack({ alignContent: Alignment.TopStart }) {
      // 常驻 surface：首页时 1x1 隐藏，进游戏后全屏
      // Always full size: shrinking it to 1vp made the surface 3x3 px (density 2.75) and the
      // swapchain was rebuilt every frame. Visibility alone hides it on the home screen.
      XComponent({ id: 'mhguSurface', type: XComponentType.SURFACE, controller: this.xc })
        .width('100%')
        .height('100%')
        .opacity(this.inGame ? 1 : 0)
        .onAreaChange((oldArea: Area, newArea: Area) => {
          this.viewW = parseFloat(newArea.width.toString());
          this.viewH = parseFloat(newArea.height.toString());
        })
        .onTouch((event: TouchEvent) => this.onGameTouch(event))

      if (!this.inGame && this.page === 'home') {
        Scroll() {
          Column() {
            Text('MHGU 重编译').fontSize(26).fontWeight(FontWeight.Bold).margin({ top: 18, bottom: 4 })
            Text('0.4.0 · aarch64 原生').fontSize(12).fontColor('#888888').margin({ bottom: 14 })

            Column() {
              Text(this.dirValid ? '✓ 游戏文件已就绪（沙箱直读，无需每次重选）。' : '请在“游戏数据文件夹”里选包含 exefs 和 romfs 的目录。')
                .fontSize(14).fontColor(this.dirValid ? '#0a7a3f' : '#b36b00').width('100%')
              Text('游戏数据（直读）：' + (this.sourceDir || this.gameDir || '（没有文件夹）'))
                .fontSize(11).fontColor('#666666').width('100%').margin({ top: 4 })
              Text('exefs ' + (this.dirValid ? '✓' : '✗') + '    romfs ' + (this.hasRomfs ? '✓' : '✗'))
                .fontSize(11).fontColor('#666666').width('100%').margin({ top: 2 })
              Text('配置文件夹（设置/存档）：' + (this.configDir || this.ctx.filesDir))
                .fontSize(11).fontColor('#666666').width('100%').margin({ top: 4 })
            }
            .width('92%').padding(12).borderRadius(12).backgroundColor('#f2f6f3').margin({ bottom: 12 })

            Row() {
              Button('游戏数据文件夹').layoutWeight(1).height(48).fontSize(15)
                .backgroundColor('#16824b').onClick(() => this.pickGameDir())
              Button('配置文件夹').layoutWeight(1).height(48).fontSize(15)
                .backgroundColor('#8a6d1f').margin({ left: 8 }).onClick(() => this.pickConfigDir())
            }.width('92%')

            Row() {
              Button('导入 exefs').layoutWeight(1).height(44).backgroundColor('#0f5f9c')
                .onClick(() => this.importPart('exefs'))
              Button('导入 romfs').layoutWeight(1).height(44).backgroundColor('#0f5f9c').margin({ left: 8 })
                .onClick(() => this.importPart('romfs'))
            }.width('92%').margin({ top: 10 })

            Row() {
              Text('无音频模式（游戏卡住时勾上诊断）').fontSize(12).fontColor('#999999').layoutWeight(1)
              Toggle({ type: ToggleType.Checkbox, isOn: this.noAudio })
                .onChange((on: boolean) => { this.noAudio = on; })
            }.width('92%').margin({ top: 12 })

            Button('开 始 游 戏').width('92%').height(54).fontSize(19).fontWeight(FontWeight.Bold)
              .margin({ top: 6 }).backgroundColor(this.dirValid ? '#d4561f' : '#aaaaaa')
              .enabled(this.dirValid).onClick(() => this.startGame())

            Row() {
              Button('存档管理').layoutWeight(1).height(40).backgroundColor('#5a4a8a')
                .onClick(() => { this.page = 'saves'; this.refreshSaves(); })
              Button('云同步').layoutWeight(1).height(40).backgroundColor('#2d6a7a').margin({ left: 8 })
                .onClick(() => { this.page = 'cloud'; })
            }.width('92%').margin({ top: 10 })
            Row() {
              Button('日志').layoutWeight(1).height(40).backgroundColor('#6b6b6b').onClick(() => this.exportLog())
              Button('关于').layoutWeight(1).height(40).backgroundColor('#6b6b6b').margin({ left: 8 })
                .onClick(() => { this.status = 'MHGU Relink 0.4.0 · 鸿蒙原生移植 · Vulkan(Maleoon 935) · SDL3 OHOS 后端'; })
            }.width('92%').margin({ top: 8 })

            Text(this.status).fontSize(11).fontColor('#555555').margin({ top: 12 }).width('92%')
              .textAlign(TextAlign.Start).maxLines(6)
            if (this.showLog) {
              Scroll() {
                Text(this.logText || '(空)').fontSize(10).fontFamily('monospace').padding(8)
              }.width('92%').height(160).backgroundColor('#f4f4f4').margin({ top: 8 })
            }
            Text('文件要求：exefs 需含 main（1.4.0）；romfs 需含 nativeNX/system/app_shader/AppShaderPackage.mfx')
              .fontSize(10).fontColor('#999999').margin({ top: 10, bottom: 16 }).width('92%')
          }.width('100%')
        }
        .width('100%').height('100%').scrollBar(BarState.Auto)
      } else if (!this.inGame && this.page === 'saves') {
        // ---- 存档管理（对照 xth SaveImportActivity / SaveExportActivity）----
        Column() {
          Text('存档管理').fontSize(22).fontWeight(FontWeight.Bold).margin({ top: 18, bottom: 12 })
          Text('存档位置：' + this.saveSlot).fontSize(11).fontColor('#666666').width('92%').margin({ bottom: 10 })
          Text(this.saveInfo).fontSize(12).width('92%').margin({ bottom: 14 })

          Button('从文件导入存档').width('92%').height(46).fontSize(16).backgroundColor('#16824b')
            .onClick(() => this.importSave())
          Button('备份当前存档到配置文件夹').width('92%').height(46).fontSize(16)
            .backgroundColor('#0f5f9c').margin({ top: 10 }).onClick(() => this.backupSave())
          Button('刷新').width('92%').height(40).margin({ top: 10 }).backgroundColor('#6b6b6b')
            .onClick(() => this.refreshSaves())
          Button('返回').width('92%').height(44).margin({ top: 20 }).onClick(() => { this.page = 'home'; })
          Text(this.status).fontSize(11).fontColor('#555555').margin({ top: 12 }).width('92%').maxLines(6)
        }.width('100%').height('100%').padding({ left: 12, right: 12 })
      } else if (!this.inGame && this.page === 'cloud') {
        // ---- 云同步（对照 xth CloudActivity：坚果云 WebDAV）----
        Scroll() {
          Column() {
            Text('云同步').fontSize(22).fontWeight(FontWeight.Bold).margin({ top: 18, bottom: 12 })
            Text('坚果云 WebDAV，服务器 dav.jianguoyun.com。上传到 /MH存档/MHGU；3DS 应用上传的 MHXX 存档下载时自动转换。')
              .fontSize(12).fontColor('#666666').width('92%').margin({ bottom: 14 })
            Text('邮箱：' + (this.webdavUser || '(未设置)')).fontSize(12).width('92%').margin({ bottom: 8 })
            TextInput({ text: this.webdavUser, placeholder: '坚果云邮箱' })
              .width('92%').height(44).fontSize(15).margin({ bottom: 8 })
              .backgroundColor('#262626').fontColor('#FFFFFF').placeholderColor('#888888')
              .borderRadius(8).border({ width: 1, color: '#3A3A3A' }).padding({ left: 12, right: 12 })
              .onChange((v: string) => { this.webdavUser = v; })
            TextInput({ text: this.cloudPass, placeholder: '应用密码（WebDAV）' })
              .width('92%').height(44).fontSize(15).type(InputType.Password).margin({ bottom: 8 })
              .backgroundColor('#262626').fontColor('#FFFFFF').placeholderColor('#888888')
              .borderRadius(8).border({ width: 1, color: '#3A3A3A' }).padding({ left: 12, right: 12 })
              .onChange((v: string) => { this.cloudPass = v; })
            Text(this.cloudInfo).fontSize(12).width('92%').margin({ bottom: 14 }).maxLines(10)
            Row() {
              Button('保存账号').layoutWeight(1).height(42).backgroundColor('#2d6a7a').onClick(() => this.setWebdav())
              Button('测试连接').layoutWeight(1).height(42).backgroundColor('#2d6a7a').margin({ left: 8 })
                .onClick(() => this.cloudAction(0))
            }.width('92%')
            Row() {
              Button('列出存档').layoutWeight(1).height(42).backgroundColor('#16824b').margin({ top: 8 })
                .onClick(() => this.cloudAction(3))
              Button('上传存档').layoutWeight(1).height(42).backgroundColor('#16824b').margin({ top: 8, left: 8 })
                .onClick(() => this.cloudAction(1))
            }.width('92%')
            Button('下载选中存档').width('92%').height(42).backgroundColor('#8a6d1f')
              .margin({ top: 8 }).onClick(() => this.cloudAction(2))
            Button('备份到配置文件夹').width('92%').height(42).backgroundColor('#6b6b6b')
              .margin({ top: 8 }).onClick(() => { this.syncConfig(false).then(() => { this.cloudInfo = '已备份到配置文件夹'; }); })
            Button('返回').width('92%').height(44).margin({ top: 20 }).onClick(() => { this.page = 'home'; })
            Text(this.status).fontSize(11).fontColor('#555555').margin({ top: 12 }).width('92%').maxLines(6)
          }.width('100%')
        }.width('100%').height('100%').padding({ left: 12, right: 12 })
      } else if (this.inGame) {
        // Pure game view (xth-style): no overlay buttons. Leave via the system home
        // gesture; the app suspends in the background and surface recovery rebuilds
        // the picture on return.
      }
      // Text input is handled by the official system IME attached in native code
      // (ohos_inputmethod.cpp); no ArkTS overlay needed.
    }
    .width('100%').height('100%')
  }

  private onGameTouch(event: TouchEvent): void {
    try {
      const sw: number = this.viewW > 0 ? this.viewW : 1;
      const sh: number = this.viewH > 0 ? this.viewH : 1;
      const ts = event.touches;
      if (ts.length === 0) {
        this.mhgu.setTouch(2, 0, 0, 0);
        return;
      }
      let act: number = 1;
      if (event.type === TouchType.Down) act = 0;
      else if (event.type === TouchType.Up || event.type === TouchType.Cancel) act = 2;
      for (let i = 0; i < ts.length; i++) {
        const t = ts[i];
        const nx: number = t.x / sw, ny: number = t.y / sh;
        if (act === 0) this.uiLog('touch down px=' + t.x.toFixed(0) + ',' + t.y.toFixed(0) +
          ' vp=' + sw.toFixed(0) + 'x' + sh.toFixed(0) + ' -> ' + nx.toFixed(3) + ',' + ny.toFixed(3));
        this.mhgu.setTouch(act, nx, ny, t.id);
      }
    } catch (e) { /* ignore */ }
  }

  // Native writes to the app sandbox (file-service paths can't be renamed). This mirrors the
  // runtime's files folder (settings, saves, mods, cheats) between the sandbox and the folder
  // the player chose, so the real data always ends up in the picked config folder (like xth).
  private refreshSaves(): void {
    const slot: string = this.ctx.filesDir + '/Saves/save_0';
    this.saveSlot = slot;
    try {
      const sys = fs.statSync(slot + '/system');
      const bak = fs.statSync(slot + '/system_backup');
      this.saveInfo = 'system: ' + sys.size + ' 字节；system_backup: ' + bak.size + ' 字节';
    } catch (e) {
      this.saveInfo = '尚未发现存档（进入游戏存档后会出现）';
    }
  }

  private async importSave(): Promise<void> {
    try {
      const options = new picker.DocumentSelectOptions();
      options.maxSelectNumber = 1;
      const uris = await new picker.DocumentViewPicker(this.ctx).select(options);
      if (uris.length === 0) { this.status = '已取消'; return; }
      // Picker-file URIs are only valid through the file service: open the URI directly
      // (a mapped path would fail with ENOENT, unlike the persisted folder grant).
      const srcUri: string = uris[0];
      const slot: string = this.ctx.filesDir + '/Saves/save_0';
      if (!fs.accessSync(slot)) fs.mkdirSync(slot);
      const dst: string = slot + '/system.import';
      const sfd = fs.openSync(srcUri, fs.OpenMode.READ_ONLY);
      const dfd = fs.openSync(dst, fs.OpenMode.READ_WRITE | fs.OpenMode.CREATE | fs.OpenMode.TRUNC);
      try { fs.copyFileSync(sfd.fd, dfd.fd); } finally { fs.closeSync(sfd); fs.closeSync(dfd); }
      // Keep the live save as a timestamped backup; the runtime applies system.import on next start.
      const stamp: string = Date.now().toString();
      const backup: string = this.ctx.filesDir + '/MHGURecomp/save_backups/' + stamp;
      try {
        if (!fs.accessSync(backup)) fs.mkdirSync(backup);
        if (fs.accessSync(slot + '/system')) fs.copyFileSync(slot + '/system', backup + '/system');
        if (fs.accessSync(slot + '/system_backup')) fs.copyFileSync(slot + '/system_backup', backup + '/system_backup');
      } catch (e2) { /* backup best-effort */ }
      this.status = '存档已导入，下次启动游戏生效（旧存档已备份）';
      this.uiLog('save imported from ' + srcUri);
      this.refreshSaves();
    } catch (e) { this.status = '存档导入失败: ' + this.err(e); this.uiLog('save import failed: ' + this.err(e)); }
  }

  private async backupSave(): Promise<void> {
    const dst: string = this.configDir;
    if (!dst || dst === this.ctx.filesDir) { this.status = '请先选择配置文件夹'; return; }
    await this.syncConfig(false);
    this.status = '存档与设置已备份到 ' + dst;
  }

  private async setWebdav(): Promise<void> {
    // Credentials are kept in preferences, never logged.
    try {
      const pref = await preferences.getPreferences(this.ctx, 'mhgu_settings');
      await pref.put('webdav_user', this.webdavUser);
      await pref.put('webdav_pass', this.cloudPass);
      await pref.flush();
      this.cloudInfo = this.webdavUser ? '账号已保存' : '请先填入邮箱与应用密码';
    } catch (e) { this.status = '保存云账号失败: ' + this.err(e); }
  }

  private cloudAction(action: number): void {
    if (!this.webdavUser || !this.cloudPass) {
      this.cloudInfo = '请先填入坚果云邮箱与应用密码';
      return;
    }
    const savePath: string = this.ctx.filesDir + '/Saves/save_0/system';
    try {
      if (action === 0) {
        const rc: number = this.mhgu.cloud(0, this.webdavUser, this.cloudPass) as number;
        this.cloudInfo = rc === 0 ? '✓ 连接成功' : '连接失败（code ' + rc.toString() + '）';
      } else if (action === 1) {
        if (!fs.accessSync(savePath)) { this.cloudInfo = '没有可上传的存档（先进入游戏存档）'; return; }
        const rc: number = this.mhgu.cloud(1, this.webdavUser, this.cloudPass, savePath) as number;
        this.cloudInfo = rc === 0 ? '✓ 存档已上传到 /MH存档/MHGU' : '上传失败（code ' + rc.toString() + '）';
      } else if (action === 2) {
        const rc: number = this.mhgu.cloud(2, this.webdavUser, this.cloudPass, savePath) as number;
        this.cloudInfo = rc === 0 ? '✓ 存档已下载' : '下载失败（code ' + rc.toString() + '）';
      } else if (action === 3) {
        const res: number | string = this.mhgu.cloud(3, this.webdavUser, this.cloudPass);
        this.cloudInfo = typeof res === 'string' ? (res.length > 0 ? res : '(云端无存档)') : '列表失败（code ' + res.toString() + '）';
      }
      this.uiLog('cloud action ' + action.toString() + ' -> ' + JSON.stringify(this.cloudInfo));
    } catch (e) { this.cloudInfo = '云操作异常: ' + this.err(e); }
  }

  private async syncConfig(toSandbox: boolean): Promise<void> {
    const picked: string = this.configDir;
    if (!picked || picked === this.ctx.filesDir) return;
    const from: string = toSandbox ? picked : this.ctx.filesDir;
    const to: string = toSandbox ? this.ctx.filesDir : picked;
    const skip: string[] = ['game', 'date', 'mhgu.log', 'ui.log', 'lib', 'natives', 'setsurface.log',
                            'apply_surface.log', 'gamedir_raw.log', 'gamelib_path.log',
                            'pathprobe.log', 'stub_start.log'];
    try {
      if (!fs.accessSync(to)) fs.mkdirSync(to);
      /* Earlier builds mistakenly copied the picked folder's date/ (12.3 GB of game data)
         into the sandbox, doubling the footprint and getting it wiped by the system. */
      if (toSandbox) this.removeTree(to + '/date');
      /* Lift xth-style touch layouts: the picked folder may keep them in a
         touch_layouts/ subfolder, but the runtime loads touch_layout_*.txt from the
         sandbox root (relative cwd). Copy them up so old layouts work directly. */
      if (toSandbox) {
        try {
          const tlDir: string = from + '/touch_layouts';
          const tlNames: string[] = fs.listFileSync(tlDir);
          let lifted: number = 0;
          for (let t = 0; t < tlNames.length; t++) {
            const n: string = tlNames[t];
            if (!/^touch_layout/.test(n)) continue;
            const sfd = fs.openSync(tlDir + '/' + n, fs.OpenMode.READ_ONLY);
            const tfd = fs.openSync(to + '/' + n, fs.OpenMode.READ_WRITE | fs.OpenMode.CREATE | fs.OpenMode.TRUNC);
            try { fs.copyFileSync(sfd.fd, tfd.fd); } finally { fs.closeSync(sfd); fs.closeSync(tfd); }
            lifted++;
          }
          if (lifted > 0) this.uiLog('touch layouts lifted from touch_layouts/: ' + lifted.toString());
        } catch (e7) { /* no touch_layouts/ subfolder: fine */ }
      }
      const names: string[] = fs.listFileSync(from);
      const counter: number[] = [0, 0];
      for (let i = 0; i < names.length; i++) {
        const n: string = names[i];
        if (skip.indexOf(n) >= 0) continue;
        const sf: string = from + '/' + n, tf: string = to + '/' + n;
        let st: fs.Stat | null = null;
        try { st = fs.statSync(sf); } catch (e) { continue; }
        if (st === null) continue;
        if (st.isDirectory()) {
          await this.copyTreeAsync(sf, tf, counter);
        } else {
          try {
            const dt = fs.statSync(tf);
            if (dt.size === st.size) { counter[1]++; continue; }  // same size: treat as already synced
          } catch (e2) { /* copy */ }
          const sfd = fs.openSync(sf, fs.OpenMode.READ_ONLY);
          const tfd = fs.openSync(tf, fs.OpenMode.READ_WRITE | fs.OpenMode.CREATE | fs.OpenMode.TRUNC);
          try { fs.copyFileSync(sfd.fd, tfd.fd); } finally { fs.closeSync(sfd); fs.closeSync(tfd); }
          counter[0]++;
        }
      }
      this.uiLog('syncConfig ' + (toSandbox ? 'IN' : 'OUT') + ' new=' + counter[0].toString() + ' skip=' + counter[1].toString());
    } catch (e) { this.uiLog('syncConfig ' + (toSandbox ? 'IN' : 'OUT') + ' failed: ' + this.err(e)); }
  }

  private startGame(): void {
    this.inGame = true;
    // Pull the player's settings/saves/mods from the picked config folder before the game starts.
    this.syncConfig(true).then(() => { setTimeout(() => { this.start(); }, 600); });
  }

  private exitGame(): void {
    // Push everything the game wrote (settings, saves, mods, cheats) back to the picked config folder.
    this.syncConfig(false).then(() => { this.inGame = false; });
  }
}
