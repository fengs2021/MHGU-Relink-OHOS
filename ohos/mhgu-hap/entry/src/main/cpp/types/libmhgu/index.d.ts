// libmain.so — MHGU Recomp HarmonyOS NAPI bridge
export const start: (filesDir: string, gameDir: string, surfaceId?: string, width?: number, height?: number, configDir?: string) => string;
export const isStarted: () => boolean;
export const setSurface: (surfaceId: string, width: number, height: number) => number;
export const setTouch: (action: number, nx: number, ny: number, id: number) => number;
export const toggleMenu: () => number;
export const isTextInput: () => number;
export const setEnv: (key: string, value: string) => number;
export const textInput: (text: string, action: number) => number;
export const cloud: (action: number, user: string, pass: string, path?: string) => number | string;
export const getLog: (filesDir?: string) => string;
