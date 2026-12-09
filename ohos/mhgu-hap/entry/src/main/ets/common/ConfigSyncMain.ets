// Main-thread, CHUNKED mirror sync.
//
// Why not a TaskPool worker: for the config folder (a file-service virtual area) a worker thread's
// listFileSync/openSync do not just fail, they STALL — the job sat in "count" until the 120 s ceiling.
// The main thread has the live grant and works (measured: list=22, listMods=24, read ok, write ok), but
// a naive sync there trips HarmonyOS's 6 s watchdog (THREAD_BLOCK_6S). So: run it here, and yield to the
// event loop every ~400 ms so the UI thread keeps breathing.
import { fileIo as fs } from '@kit.CoreFileKit';
import { sListAny, sIsDirAny, sOpenAny, sCreateAny, sSameFile, sRemoveTree, sWriteProgress, SYNC_SKIP, MIRROR_PROTECT } from './ConfigSyncHelpers';

export interface SyncCfg {
  configDir: string;
  configUri: string;
  filesDir: string;
}

interface Entry {
  rel: string;
  p: string;
  u: string;
}

const BUDGET_MS: number = 400;

function yieldNow(): Promise<void> {
  return new Promise<void>((resolve) => { setTimeout(() => { resolve(); }, 0); });
}

function nowMs(): number {
  return Date.now();
}

// mkdir -p for a sandbox path
function mkdirp(path: string): void {
  if (fs.accessSync(path)) return;
  const parent: string = path.substring(0, path.lastIndexOf('/'));
  if (parent.length > 0 && parent !== path) mkdirp(parent);
  try { fs.mkdirSync(path); } catch (e) { /* raced or exists */ }
}

// Walk the config side into a flat file list, yielding while walking.
export async function collectConfigFiles(c: SyncCfg, prog: string): Promise<Entry[]> {
  const files: Entry[] = [];
  const stack: Entry[] = [{ rel: '', p: c.configDir, u: c.configUri }];
  let last = nowMs();
  while (stack.length > 0) {
    const cur: Entry = stack.pop() as Entry;
    const names = sListAny(cur.p, cur.u);
    if (names === null) continue;
    for (let i = 0; i < names.length; i++) {
      const n: string = names[i];
      const rel: string = cur.rel.length === 0 ? n : cur.rel + '/' + n;
      const p: string = cur.p ? cur.p + '/' + n : '';
      const u: string = cur.u ? cur.u + '/' + n : '';
      if (sIsDirAny(p, u)) {
        stack.push({ rel: rel, p: p, u: u });
      } else {
        files.push({ rel: rel, p: p, u: u });
      }
    }
    if (nowMs() - last > BUDGET_MS) {
      sWriteProgress(prog, 'count ' + files.length.toString());
      await yieldNow();
      last = nowMs();
    }
  }
  return files;
}

// Copy the files the sandbox is missing or has changed; returns [copied, skipped, failed].
export async function copyConfigFiles(c: SyncCfg, files: Entry[], prog: string): Promise<number[]> {
  const counter: number[] = [0, 0, 0];
  const total: number = files.length;
  let last = nowMs();
  for (let i = 0; i < total; i++) {
    const f: Entry = files[i];
    if (SYNC_SKIP.indexOf(f.rel) >= 0 && f.rel.indexOf('/') < 0) continue;
    const dst: string = c.filesDir + '/' + f.rel;
    if (sSameFile(f.p, f.u, dst)) {
      counter[1]++;
    } else {
      const slash: number = dst.lastIndexOf('/');
      if (slash > 0) mkdirp(dst.substring(0, slash));
      const sf = sOpenAny(f.p, f.u);
      if (sf < 0) {
        counter[2]++;
      } else {
        const df = sCreateAny(dst, '');
        if (df < 0) {
          fs.closeSync(sf);
          counter[2]++;
        } else {
          try { fs.copyFileSync(sf, df); counter[0]++; }
          catch (e) { counter[2]++; }
          finally { fs.closeSync(sf); fs.closeSync(df); }
        }
      }
    }
    if (nowMs() - last > BUDGET_MS) {
      const pct: number = Math.min(99, Math.round((i + 1) * 100 / total));
      sWriteProgress(prog, 'copy ' + pct.toString() + ' ' + (i + 1).toString() + '/' + total.toString() +
        ' new=' + counter[0].toString() + ' same=' + counter[1].toString() + ' fail=' + counter[2].toString());
      await yieldNow();
      last = nowMs();
    }
  }
  return counter;
}

// Delete sandbox entries the config side does not have (never touches skipped/protected names).
export async function mirrorDeleteSandbox(c: SyncCfg, have: string[], prog: string): Promise<number> {
  const set = new Set<string>();
  for (let i = 0; i < have.length; i++) set.add(have[i]);
  let removed = 0;
  const stack: string[] = [''];
  let last = nowMs();
  while (stack.length > 0) {
    const rel: string = stack.pop() as string;
    const dir: string = rel.length === 0 ? c.filesDir : c.filesDir + '/' + rel;
    let names: string[] = [];
    try { names = fs.listFileSync(dir); } catch (e) { continue; }
    for (let i = 0; i < names.length; i++) {
      const n: string = names[i];
      if (rel.length === 0 && (SYNC_SKIP.indexOf(n) >= 0 || MIRROR_PROTECT.indexOf(n) >= 0)) continue;
      const childRel: string = rel.length === 0 ? n : rel + '/' + n;
      if (set.has(childRel)) continue;              // a known config file/folder: keep
      let isDir = false;
      try { isDir = fs.statSync(c.filesDir + '/' + childRel).isDirectory(); } catch (e2) { continue; }
      if (isDir) {
        stack.push(childRel);                        // descend: it may hold config children
      } else {
        sRemoveTree(c.filesDir + '/' + childRel);
        removed++;
      }
    }
    if (nowMs() - last > BUDGET_MS) {
      sWriteProgress(prog, 'delete ' + removed.toString());
      await yieldNow();
      last = nowMs();
    }
  }
  return removed;
}

// Sandbox -> config folder (settings the game wrote, saves, mods). Chunked the same way.
export async function syncOutMain(c: SyncCfg, prog: string): Promise<string> {
  try {
    const out: Entry[] = [];
    const stack: string[] = [''];
    while (stack.length > 0) {
      const rel: string = stack.pop() as string;
      const dir: string = rel.length === 0 ? c.filesDir : c.filesDir + '/' + rel;
      let names: string[] = [];
      try { names = fs.listFileSync(dir); } catch (e) { continue; }
      for (let i = 0; i < names.length; i++) {
        const n: string = names[i];
        if (rel.length === 0 && SYNC_SKIP.indexOf(n) >= 0) continue;
        if (rel.length === 0 && MIRROR_PROTECT.indexOf(n) >= 0) continue;
        const childRel: string = rel.length === 0 ? n : rel + '/' + n;
        let isDir = false;
        try { isDir = fs.statSync(c.filesDir + '/' + childRel).isDirectory(); } catch (e2) { continue; }
        if (isDir) stack.push(childRel);
        else out.push({ rel: childRel, p: c.filesDir + '/' + childRel, u: '' });
      }
    }
    const counter: number[] = [0, 0, 0];
    let last = nowMs();
    for (let i = 0; i < out.length; i++) {
      const f: Entry = out[i];
      const sf = sOpenAny(f.p, '');
      if (sf < 0) { counter[2]++; continue; }
      const df = sCreateAny(c.configDir + '/' + f.rel, c.configUri + '/' + f.rel);
      if (df < 0) { fs.closeSync(sf); counter[2]++; }
      else {
        try { fs.copyFileSync(sf, df); counter[0]++; }
        catch (e3) { counter[2]++; }
        finally { fs.closeSync(sf); fs.closeSync(df); }
      }
      if (nowMs() - last > BUDGET_MS) {
        const pct: number = Math.min(99, Math.round((i + 1) * 100 / out.length));
        sWriteProgress(prog, 'copy ' + pct.toString() + ' ' + (i + 1).toString() + '/' + out.length.toString());
        await yieldNow();
        last = nowMs();
      }
    }
    sWriteProgress(prog, 'done out ' + counter[0].toString() + ' failed=' + counter[2].toString());
    return 'ok out=' + counter[0].toString() + ' failed=' + counter[2].toString() + ' total=' + out.length.toString();
  } catch (e) {
    const er = e as Error;
    return 'failed: ' + (er && er.message ? er.message : JSON.stringify(e));
  }
}

// Full IN sync (config folder -> sandbox). The game data folder is excluded.
export async function syncInMain(c: SyncCfg, prog: string): Promise<string> {
  try {
    const files: Entry[] = await collectConfigFiles(c, prog);
    sWriteProgress(prog, 'copy 0 0/' + files.length.toString());
    const counter: number[] = await copyConfigFiles(c, files, prog);
    const rels: string[] = [];
    for (let i = 0; i < files.length; i++) {
      const r: string = files[i].rel;
      // every ancestor directory counts as "present" so the mirror delete keeps them
      let acc = '';
      const parts: string[] = r.split('/');
      for (let k = 0; k < parts.length - 1; k++) {
        acc = acc.length === 0 ? parts[k] : acc + '/' + parts[k];
        rels.push(acc);
      }
      rels.push(r);
    }
    const removed: number = await mirrorDeleteSandbox(c, rels, prog);
    // game data that may live inside the config folder is never mirrored in
    if (fs.accessSync(c.filesDir + '/date')) sRemoveTree(c.filesDir + '/date');
    sWriteProgress(prog, 'done ' + counter[0].toString() + '/' + counter[1].toString() +
      ' failed=' + counter[2].toString() + ' removed=' + removed.toString() + ' total=' + files.length.toString());
    return 'ok new=' + counter[0].toString() + ' skip=' + counter[1].toString() +
      ' failed=' + counter[2].toString() + ' removed=' + removed.toString() + ' total=' + files.length.toString();
  } catch (e) {
    const er = e as Error;
    return 'failed: ' + (er && er.message ? er.message : JSON.stringify(e));
  }
}
