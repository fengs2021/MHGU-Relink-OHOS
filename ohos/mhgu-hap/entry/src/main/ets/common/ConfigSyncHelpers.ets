// File helpers for the TaskPool config sync.
//
// Device-verified (2026-12-09, HarmonyOS NEXT API 26, probe app results):
//   * a folder picked by DocumentViewPicker + persistPermission keeps its grant across process restart
//     (checkPersistentPermission=true, activatePermission ok, list works) -- but an app REINSTALL wipes it;
//   * with a live grant the PATH form works for list/open/write/copyDir;
//   * the URI form is the fallback (some virtual areas only answer to it);
//   * plain paths under /storage/media/100/... are unreachable without restricted ACL permissions.
// So: always try path first, then uri, for every single operation, and never treat a failed probe as
// "the file does not exist" when deciding to delete something.
import { fileIo as fs } from '@kit.CoreFileKit';

export const SYNC_SKIP: string[] = ['game', 'date', 'mhgu.log', 'ui.log', 'lib', 'natives', 'setsurface.log',
  'apply_surface.log', 'gamedir_raw.log', 'gamelib_path.log', 'pathprobe.log', 'stub_start.log',
  'mods_import.zip', 'hdc_probe.txt', 'control.txt', 'sync_progress.txt', 'config_dirty.txt',
  'probe-report.txt', 'mtx-uri.txt', 'mtx-path.txt'];

export const MIRROR_PROTECT: string[] = ['load_order.txt'];

const NL: string = String.fromCharCode(10);

export function sClose(fd: number): void {
  if (fd >= 0) { try { fs.closeSync(fd); } catch (e) { /* ignore */ } }
}

// List a directory: path form first, then uri form. null = neither worked.
export function sListAny(p: string, u: string): string[] | null {
  if (p) {
    try { return fs.listFileSync(p); } catch (e) { /* try uri */ }
  }
  if (u) {
    try { return fs.listFileSync(u); } catch (e2) { return null; }
  }
  return null;
}

export function sIsDirAny(p: string, u: string): boolean {
  return sListAny(p, u) !== null;
}

// Open read-only: path then uri. -1 when both fail.
export function sOpenAny(p: string, u: string): number {
  if (p) {
    try { return fs.openSync(p, fs.OpenMode.READ_ONLY).fd; } catch (e) { /* try uri */ }
  }
  if (u) {
    try { return fs.openSync(u, fs.OpenMode.READ_ONLY).fd; } catch (e2) { return -1; }
  }
  return -1;
}

// Open for create/truncate: path then uri.
export function sCreateAny(p: string, u: string): number {
  const mode: number = fs.OpenMode.READ_WRITE | fs.OpenMode.CREATE | fs.OpenMode.TRUNC;
  if (p) {
    try { return fs.openSync(p, mode).fd; } catch (e) { /* try uri */ }
  }
  if (u) {
    try { return fs.openSync(u, mode).fd; } catch (e2) { return -1; }
  }
  return -1;
}

// Copy config-side (path/uri) -> sandbox path. Returns bytes, or -1.
export function sCopyIn(p: string, u: string, dst: string): number {
  const sf = sOpenAny(p, u);
  if (sf < 0) return -1;
  let df = -1;
  try {
    df = fs.openSync(dst, fs.OpenMode.READ_WRITE | fs.OpenMode.CREATE | fs.OpenMode.TRUNC).fd;
    fs.copyFileSync(sf, df);
    return fs.statSync(df).size;
  } catch (e) { return -1; }
  finally { sClose(sf); sClose(df); }
}

// Copy sandbox file -> config side (path/uri). Returns bytes, or -1.
export function sCopyOut(src: string, p: string, u: string): number {
  let sf = -1;
  try { sf = fs.openSync(src, fs.OpenMode.READ_ONLY).fd; } catch (e) { return -1; }
  const df = sCreateAny(p, u);
  if (df < 0) { sClose(sf); return -1; }
  try {
    fs.copyFileSync(sf, df);
    return fs.statSync(df).size;
  } catch (e2) { return -1; }
  finally { sClose(sf); sClose(df); }
}

// Same content? src by path/uri, dst is a sandbox path.
export function sSameFile(p: string, u: string, dst: string): boolean {
  const sf = sOpenAny(p, u);
  if (sf < 0) return false;
  let df = -1;
  try {
    df = fs.openSync(dst, fs.OpenMode.READ_ONLY).fd;
    const sa: fs.Stat = fs.statSync(sf);
    const sb: fs.Stat = fs.statSync(df);
    if (sa.size !== sb.size) return false;
    const CH = 262144;
    const ba = new ArrayBuffer(CH);
    const bb = new ArrayBuffer(CH);
    let off: number = 0;
    while (off < sa.size) {
      const n: number = fs.readSync(sf, ba, { offset: off, length: CH });
      const m: number = fs.readSync(df, bb, { offset: off, length: CH });
      if (n !== m) return false;
      const va = new Uint8Array(ba, 0, n);
      const vb = new Uint8Array(bb, 0, m);
      for (let i = 0; i < n; i++) if (va[i] !== vb[i]) return false;
      off += n;
      if (n === 0) break;
    }
    return true;
  } catch (e2) { return false; }
  finally { sClose(sf); sClose(df); }
}

export function sRemoveTree(p: string): void {
  let isDir = false;
  try { isDir = fs.statSync(p).isDirectory(); } catch (e) { return; }
  if (!isDir) {
    try { fs.unlinkSync(p); } catch (e) { }
    return;
  }
  let names: string[] = [];
  try { names = fs.listFileSync(p); } catch (e) { return; }
  for (let i = 0; i < names.length; i++) sRemoveTree(p + '/' + names[i]);
  try { fs.rmdirSync(p); } catch (e) { }
}

export function sWriteProgress(file: string, line: string): void {
  try {
    const fd = fs.openSync(file, fs.OpenMode.READ_WRITE | fs.OpenMode.CREATE | fs.OpenMode.TRUNC).fd;
    fs.writeSync(fd, line);
    fs.closeSync(fd);
  } catch (e) { /* best-effort */ }
}

// Count config-side files (listing only, path then uri).
export function sCountTree(p: string, u: string, out: number[]): void {
  const names = sListAny(p, u);
  if (names === null) return;
  for (let i = 0; i < names.length; i++) {
    const cp: string = p ? p + '/' + names[i] : '';
    const cu: string = u ? u + '/' + names[i] : '';
    if (sIsDirAny(cp, cu)) sCountTree(cp, cu, out);
    else out[0]++;
  }
}

// Copy config tree -> sandbox (path first, uri fallback), reporting progress.
export function sCopyTreeIn(p: string, u: string, to: string, skip: string[], counter: number[],
                           progFile: string, totalFiles: number, doneFiles: number): number {
  if (!fs.accessSync(to)) fs.mkdirSync(to);
  const names = sListAny(p, u);
  if (names === null) return doneFiles;
  for (let i = 0; i < names.length; i++) {
    const n: string = names[i];
    if (skip.indexOf(n) >= 0) continue;
    const cp: string = p ? p + '/' + n : '';
    const cu: string = u ? u + '/' + n : '';
    const t: string = to + '/' + n;
    if (sIsDirAny(cp, cu)) {
      doneFiles = sCopyTreeIn(cp, cu, t, [], counter, progFile, totalFiles, doneFiles);
    } else {
      if (sSameFile(cp, cu, t)) {
        counter[1]++;
      } else {
        const w = sCopyIn(cp, cu, t);
        if (w >= 0) counter[0]++; else counter[2]++;
      }
      doneFiles++;
      if (totalFiles > 0) {
        const pct: number = Math.min(99, Math.round(doneFiles * 100 / totalFiles));
        sWriteProgress(progFile, 'copy ' + pct.toString() + ' ' + doneFiles.toString() + '/' + totalFiles.toString());
      }
    }
  }
  return doneFiles;
}

// Copy sandbox tree -> config side (used by the OUT direction and the log save).
export function sCopyTreeOut(from: string, toP: string, toU: string, skip: string[], counter: number[]): void {
  let names: string[] = [];
  try { names = fs.listFileSync(from); } catch (e) { return; }
  for (let i = 0; i < names.length; i++) {
    const n: string = names[i];
    if (skip.indexOf(n) >= 0) continue;
    const s: string = from + '/' + n;
    let isDir = false;
    try { isDir = fs.statSync(s).isDirectory(); } catch (e2) { continue; }
    if (isDir) {
      sCopyTreeOut(s, toP + '/' + n, toU + '/' + n, [], counter);
    } else {
      const w = sCopyOut(s, toP + '/' + n, toU + '/' + n);
      if (w >= 0) counter[0]++; else counter[2]++;
    }
  }
}

// Mirror-delete: sandbox entries the config side no longer has. Refuses to act when the config listing
// failed (we cannot know what should be there, and deleting would wipe the mods).
export function sMirrorDelete(p: string, u: string, to: string, counter: number[]): void {
  if (!fs.accessSync(to)) return;
  const cfg = sListAny(p, u);
  if (cfg === null) return;
  let names: string[] = [];
  try { names = fs.listFileSync(to); } catch (e) { return; }
  for (let i = 0; i < names.length; i++) {
    const n: string = names[i];
    if (SYNC_SKIP.indexOf(n) >= 0 || MIRROR_PROTECT.indexOf(n) >= 0) continue;
    const t: string = to + '/' + n;
    const cp: string = p ? p + '/' + n : '';
    const cu: string = u ? u + '/' + n : '';
    if (cfg.indexOf(n) < 0) {
      sRemoveTree(t);
      counter[1]++;
    } else if (sIsDirAny(cp, cu)) {
      sMirrorDelete(cp, cu, t, counter);
    }
  }
}

// Split a text file into lines without needing escape sequences.
export function sSplitLines(text: string): string[] {
  return text.split(NL);
}
