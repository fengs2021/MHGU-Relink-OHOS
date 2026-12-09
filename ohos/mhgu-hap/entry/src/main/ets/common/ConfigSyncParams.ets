// Plain serializable parameter set for the TaskPool config sync worker.
export interface ConfigSyncParams {
  configUri: string;
  configDir: string;
  filesDir: string;
  toSandbox: boolean;
}
