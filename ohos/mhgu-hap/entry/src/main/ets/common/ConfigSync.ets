// Mirror-sync the picked config folder with the app sandbox, off the UI thread.
// Runs in a TaskPool worker: copying hundreds of MB on the main thread tripped HarmonyOS's 6 s watchdog
// (THREAD_BLOCK_6S) and the system killed the app. Worker threads see the same picker grant as the main
// thread (measured), so the worker is the right place for this work.
import { taskpool } from '@kit.ArkTS';
import { fileIo as fs } from '@kit.CoreFileKit';
import { ConfigSyncParams } from './ConfigSyncParams';
import { sCountTree, sCopyTreeIn, sCopyTreeOut, sMirrorDelete, sRemoveTree, sWriteProgress, SYNC_SKIP } from './ConfigSyncHelpers';

@Concurrent
async function configSyncTask(p: ConfigSyncParams): Promise<string> {
  const prog: string = p.filesDir + '/sync_progress.txt';
  try {
    if (!fs.accessSync(p.filesDir)) fs.mkdirSync(p.filesDir);
    // counter: [copied, skipped(same), failed, removed]
    const counter: number[] = [0, 0, 0, 0];
    if (p.toSandbox) {
      sWriteProgress(prog, 'count');
      const tot: number[] = [0];
      sCountTree(p.configDir, p.configUri, tot);
      sWriteProgress(prog, 'copy 0 0/' + tot[0].toString());
      sCopyTreeIn(p.configDir, p.configUri, p.filesDir, [], counter, prog, tot[0], 0);
      sMirrorDelete(p.configDir, p.configUri, p.filesDir, counter);
      // game data inside the config folder is never mirrored into the sandbox
      if (fs.accessSync(p.filesDir + '/date')) sRemoveTree(p.filesDir + '/date');
      sWriteProgress(prog, 'done ' + counter[0].toString() + '/' + counter[1].toString() +
        ' failed=' + counter[2].toString() + ' removed=' + counter[3].toString() + ' total=' + tot[0].toString());
      return 'ok new=' + counter[0].toString() + ' skip=' + counter[1].toString() +
        ' failed=' + counter[2].toString() + ' removed=' + counter[3].toString() + ' total=' + tot[0].toString();
    }
    // OUT: sandbox -> config folder (settings, saves, mods the game wrote)
    sCopyTreeOut(p.filesDir, p.configDir, p.configUri, SYNC_SKIP, counter);
    sWriteProgress(prog, 'done out ' + counter[0].toString() + ' failed=' + counter[2].toString());
    return 'ok out=' + counter[0].toString() + ' failed=' + counter[2].toString();
  } catch (e) {
    const msg: string = (e as Error).message ? (e as Error).message : JSON.stringify(e);
    return 'failed: ' + msg;
  }
}

export async function runConfigSync(params: ConfigSyncParams): Promise<string> {
  const task: taskpool.Task = new taskpool.Task(configSyncTask, params);
  const r = await taskpool.execute(task) as string;
  return r;
}
