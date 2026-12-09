import { common, abilityAccessCtrl, Permissions } from '@kit.AbilityKit';
import { picker, fileIo as fs, fileUri, fileShare } from '@kit.CoreFileKit';
import { hilog } from '@kit.PerformanceAnalysisKit';
import { preferences } from '@kit.ArkData';
import { runWorkerProbe, ProbeArgs } from '../common/WorkerProbe';

@Entry
@Component
struct Index {
  @State lines: string[] = [];
  @State pickedUri: string = '';
  @State pickedPath: string = '';
  @State busy: boolean = false;
  private ctx: common.UIAbilityContext = getContext(this) as common.UIAbilityContext;

  aboutToAppear(): void {
    setTimeout(() => { this.bootCheck(); }, 600);
  }

  /* Restart test: is a picker grant still alive in a fresh process? checkPersistentPermission tells the
     persisted state, activate tries to re-arm it, then we list/read to see what actually works. */
  private async bootCheck(): Promise<void> {
    await this.probePermsAndPaths();
    try {
      const pref = await preferences.getPreferences(this.ctx, 'probe');
      const saved: string = await pref.get('uri', '') as string;
      if (saved.length === 0) { this.log('RESTART no saved uri yet (pick a folder first)'); return; }
      this.pickedUri = saved;
      let mapped = '';
      try { mapped = new fileUri.FileUri(saved).path; } catch (e0) { /* ignore */ }
      this.pickedPath = mapped;
      this.log('RESTART saved uri=' + saved);
      const pol: fileShare.PolicyInfo[] = [
        { uri: saved, operationMode: fileShare.OperationMode.READ_MODE | fileShare.OperationMode.WRITE_MODE },
      ];
      try {
        const st = await fileShare.checkPersistentPermission(pol);
        this.log('RESTART checkPersistentPermission=' + JSON.stringify(st));
      } catch (e1) { this.log('RESTART check threw: ' + this.err(e1)); }
      try {
        await fileShare.activatePermission(pol);
        this.log('RESTART activate ok');
      } catch (e2) { this.log('RESTART activate threw: ' + this.err(e2)); }
      let ln = -1;
      try { ln = fs.listFileSync(mapped).length; } catch (e3) { ln = -1; }
      this.log('RESTART list by saved path=' + ln.toString());
      this.saveReport();
    } catch (e) { this.log('RESTART boot check threw: ' + this.err(e)); }
  }

  private log(s: string): void {
    this.lines = this.lines.concat([s]);
    hilog.info(0x4D4755, 'FileProbe', '%{public}s', s);
  }
  private err(e: object): string {
    const er = e as Error;
    return er && er.message ? er.message : JSON.stringify(e);
  }

  private async requestPerms(): Promise<void> {
    try {
      const at = abilityAccessCtrl.createAtManager();
      const perms: Array<Permissions> = [
        'ohos.permission.READ_WRITE_DOWNLOAD_DIRECTORY',
        'ohos.permission.READ_WRITE_DOCUMENTS_DIRECTORY',
      ];
      const res = await at.requestPermissionsFromUser(this.ctx, perms);
      const codes: number[] = res.authResults as number[];
      const ok: boolean = codes.length > 0 && codes.every((c: number) => c === 0);
      this.log('PERM results=' + JSON.stringify(codes) + ' allGranted=' + ok.toString());
    } catch (e) { this.log('PERM threw: ' + this.err(e)); }
  }

  private probePath(tag: string, p: string): void {
    let access = false;
    try { access = !!fs.accessSync(p); } catch (e) { access = false; }
    let listN = -1;
    try { listN = fs.listFileSync(p).length; } catch (e2) { listN = -1; }
    let isDir = false;
    try { isDir = fs.statSync(p).isDirectory(); } catch (e3) { isDir = false; }
    this.log('PATH[' + tag + '] access=' + access.toString() + ' list=' + listN.toString() +
      ' dir=' + isDir.toString() + '  ' + p);
  }

  private async probePermsAndPaths(): Promise<void> {
    this.log('=== start ' + new Date().toISOString() + ' ===');
    await this.requestPerms();
    this.log('--- paths ---');
    this.probePath('media-mhgu', '/storage/media/100/local/files/Docs/HO_DATA_EXT_MISC/MHGU');
    this.probePath('virtual-mhgu', '/storage/Users/currentUser/HO_DATA_EXT_MISC/MHGU');
    this.probePath('sandbox', this.ctx.filesDir);
    this.saveReport();
  }

  private async pickAndProbe(): Promise<void> {
    if (this.busy) return;
    this.busy = true;
    try {
      const opt = new picker.DocumentSelectOptions();
      opt.maxSelectNumber = 1;
      opt.selectMode = picker.DocumentSelectMode.FOLDER;
      const uris = await new picker.DocumentViewPicker(this.ctx).select(opt);
      if (uris.length === 0) { this.log('PICK cancelled'); this.busy = false; return; }
      this.pickedUri = uris[0];
      try {
        const pref = await preferences.getPreferences(this.ctx, 'probe');
        await pref.put('uri', uris[0]);
        await pref.flush();
      } catch (eS) { this.log('PICK save uri failed: ' + this.err(eS)); }
      let mapped = '';
      try { mapped = new fileUri.FileUri(uris[0]).path; } catch (e0) { this.log('PICK FileUri threw: ' + this.err(e0)); }
      this.pickedPath = mapped;
      this.log('PICK uri=' + this.pickedUri);
      this.log('PICK path=' + this.pickedPath);
      try {
        const pol: fileShare.PolicyInfo[] = [
          { uri: uris[0], operationMode: fileShare.OperationMode.READ_MODE | fileShare.OperationMode.WRITE_MODE },
        ];
        await fileShare.persistPermission(pol);
        this.log('GRANT persist ok');
        await fileShare.activatePermission(pol);
        this.log('GRANT activate ok');
      } catch (e1) { this.log('GRANT threw: ' + this.err(e1)); }

      this.log('--- MAIN THREAD ---');
      this.mainMatrix();
      this.log('--- WORKER THREAD ---');
      try {
        const a: ProbeArgs = { uri: this.pickedUri, path: this.pickedPath, sandbox: this.ctx.filesDir };
        const wr: string = await runWorkerProbe(a);
        const parts: string[] = wr.split('\n');
        for (let i = 0; i < parts.length; i++) this.log(parts[i]);
      } catch (e2) { this.log('WORKER threw: ' + this.err(e2)); }
      this.saveReport();
    } catch (e) { this.log('PICK+PROBE threw: ' + this.err(e)); }
    this.busy = false;
  }

  private mainMatrix(): void {
    let names: string[] = [];
    let lU = -1;
    try { names = fs.listFileSync(this.pickedUri); lU = names.length; } catch (e) { lU = -1; }
    let lP = -1;
    try { lP = fs.listFileSync(this.pickedPath).length; } catch (e2) { lP = -1; }
    this.log('MAIN list  uri=' + lU.toString() + '  path=' + lP.toString());
    let wU = false;
    try {
      const f = fs.openSync(this.pickedUri + '/w-main.txt', fs.OpenMode.READ_WRITE | fs.OpenMode.CREATE | fs.OpenMode.TRUNC);
      fs.writeSync(f.fd, 'main');
      fs.closeSync(f.fd);
      wU = true;
    } catch (e3) { wU = false; }
    let wP = false;
    try {
      const f2 = fs.openSync(this.pickedPath + '/w-main-path.txt', fs.OpenMode.READ_WRITE | fs.OpenMode.CREATE | fs.OpenMode.TRUNC);
      fs.writeSync(f2.fd, 'main-path');
      fs.closeSync(f2.fd);
      wP = true;
    } catch (e4) { wP = false; }
    this.log('MAIN write uri=' + wU.toString() + '  path=' + wP.toString());
    let rb = false;
    let sz = -1;
    try {
      const f3 = fs.openSync(this.pickedUri + '/w-main.txt', fs.OpenMode.READ_ONLY);
      sz = fs.statSync(f3.fd).size;
      fs.closeSync(f3.fd);
      rb = true;
    } catch (e5) { rb = false; }
    this.log('MAIN readback uri=' + rb.toString() + '/' + sz.toString());
    let mk = false;
    try { fs.mkdirSync(this.pickedUri + '/d-main'); mk = true; } catch (e6) { mk = false; }
    this.log('MAIN mkdir uri=' + mk.toString());
    // copy the first directory entry into the sandbox
    let dirName = '';
    for (let i = 0; i < names.length; i++) {
      let isDir = false;
      try { isDir = fs.statSync(this.pickedUri + '/' + names[i]).isDirectory(); } catch (e7) { isDir = false; }
      if (isDir) { dirName = names[i]; break; }
    }
    let cpU = '-';
    let cpP = '-';
    if (dirName.length > 0) {
      try { fs.copyDirSync(this.pickedUri + '/' + dirName, this.ctx.filesDir + '/cp-main-uri', 0); cpU = 'ok'; }
      catch (e8) { cpU = 'throw'; }
      try { fs.copyDirSync(this.pickedPath + '/' + dirName, this.ctx.filesDir + '/cp-main-path', 0); cpP = 'ok'; }
      catch (e9) { cpP = 'throw'; }
    }
    this.log('MAIN copyDir(' + dirName + ') uri=' + cpU + '  path=' + cpP);
  }

  private saveReport(): void {
    const text: string = this.lines.join('\n') + '\n';
    try {
      const f = fs.openSync(this.ctx.filesDir + '/probe-report.txt',
        fs.OpenMode.READ_WRITE | fs.OpenMode.CREATE | fs.OpenMode.TRUNC);
      fs.writeSync(f.fd, text);
      fs.closeSync(f.fd);
    } catch (e) { /* ignore */ }
    if (this.pickedUri) {
      try {
        const f2 = fs.openSync(this.pickedUri + '/probe-report.txt',
          fs.OpenMode.READ_WRITE | fs.OpenMode.CREATE | fs.OpenMode.TRUNC);
        fs.writeSync(f2.fd, text);
        fs.closeSync(f2.fd);
      } catch (e2) { /* ignore */ }
    }
  }

  build() {
    Column({ space: 8 }) {
      Button(this.busy ? '……' : '① 选文件夹 → 主线程 vs Worker 对照')
        .width('100%').height(56).fontSize(18)
        .onClick(() => { this.pickAndProbe(); })
      Row({ space: 8 }) {
        Button('权限+路径').onClick(() => { this.probePermsAndPaths(); })
        Button('写报告').onClick(() => { this.saveReport(); })
        Button('清屏').onClick(() => { this.lines = []; })
      }.width('100%')
      Text('uri=' + this.pickedUri).fontSize(11).width('100%')
      Scroll() {
        Column({ space: 1 }) {
          ForEach(this.lines, (s: string) => {
            Text(s).fontSize(12).width('100%')
          }, (s: string, i: number) => i.toString() + s)
        }.width('100%').alignItems(HorizontalAlign.Start)
      }.layoutWeight(1).width('100%').border({ width: 1, color: '#888' })
    }.width('100%').height('100%').padding(10)
  }
}
