// Runs the same generic file-share operations inside a TaskPool worker, so the report shows whether the
// per-session picker grant reaches worker threads (that is what the game's import depends on).
import { taskpool } from '@kit.ArkTS';
import { fileIo as fs } from '@kit.CoreFileKit';

export interface ProbeArgs {
  uri: string;
  path: string;
  sandbox: string;
}

@Concurrent
function workerProbe(a: ProbeArgs): string {
  const out: string[] = [];
  let names: string[] = [];
  let lU = -1;
  try { names = fs.listFileSync(a.uri); lU = names.length; } catch (e) { lU = -1; }
  let lP = -1;
  try { lP = fs.listFileSync(a.path).length; } catch (e2) { lP = -1; }
  out.push('WORKER list  uri=' + lU.toString() + '  path=' + lP.toString());

  let wU = false;
  try {
    const f = fs.openSync(a.uri + '/w-worker.txt', fs.OpenMode.READ_WRITE | fs.OpenMode.CREATE | fs.OpenMode.TRUNC);
    fs.writeSync(f.fd, 'worker');
    fs.closeSync(f.fd);
    wU = true;
  } catch (e3) { wU = false; }
  let wP = false;
  try {
    const f2 = fs.openSync(a.path + '/w-worker-path.txt', fs.OpenMode.READ_WRITE | fs.OpenMode.CREATE | fs.OpenMode.TRUNC);
    fs.writeSync(f2.fd, 'worker-path');
    fs.closeSync(f2.fd);
    wP = true;
  } catch (e4) { wP = false; }
  out.push('WORKER write uri=' + wU.toString() + '  path=' + wP.toString());

  let rb = false;
  let sz = -1;
  try {
    const f3 = fs.openSync(a.uri + '/w-worker.txt', fs.OpenMode.READ_ONLY);
    sz = fs.statSync(f3.fd).size;
    fs.closeSync(f3.fd);
    rb = true;
  } catch (e5) { rb = false; }
  out.push('WORKER readback uri=' + rb.toString() + '/' + sz.toString());

  let mk = false;
  try { fs.mkdirSync(a.uri + '/d-worker'); mk = true; } catch (e6) { mk = false; }
  out.push('WORKER mkdir uri=' + mk.toString());

  // copy the first directory entry into the sandbox (both forms)
  let cpU = '-';
  let cpP = '-';
  let dirName = '';
  for (let i = 0; i < names.length; i++) {
    let isDir = false;
    try { isDir = fs.statSync(a.uri + '/' + names[i]).isDirectory(); } catch (e7) { isDir = false; }
    if (isDir) { dirName = names[i]; break; }
  }
  if (dirName.length > 0) {
    try { fs.copyDirSync(a.uri + '/' + dirName, a.sandbox + '/cp-worker-uri', 0); cpU = 'ok'; }
    catch (e8) { cpU = 'throw'; }
    try { fs.copyDirSync(a.path + '/' + dirName, a.sandbox + '/cp-worker-path', 0); cpP = 'ok'; }
    catch (e9) { cpP = 'throw'; }
  }
  out.push('WORKER copyDir(' + dirName + ') uri=' + cpU + '  path=' + cpP);
  return out.join('\n');
}

export async function runWorkerProbe(a: ProbeArgs): Promise<string> {
  const t: taskpool.Task = new taskpool.Task(workerProbe, a);
  return await taskpool.execute(t) as string;
}
