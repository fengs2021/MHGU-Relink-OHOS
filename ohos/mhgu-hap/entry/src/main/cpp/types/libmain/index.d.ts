// libmain.so — MHGU Recomp HarmonyOS NAPI bridge
export const start: (filesDir: string, gameDir: string) => string;
export const isStarted: () => boolean;
export const setSurface: (surfaceId: string, width: number, height: number) => number;
export const getLog: () => string;
