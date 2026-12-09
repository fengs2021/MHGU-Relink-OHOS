// libmhgu.so：小 NAPI 入口（已验证模式），dlopen 核心库 libmhgucore.so
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <dlfcn.h>
#include <napi/native_api.h>
#include <hilog/log.h>
#define LOG(...) OH_LOG_Print(LOG_APP, LOG_INFO, 0x4D4755, "MHGU", __VA_ARGS__)

static void *g_core = NULL;
static int g_started = 0;
static char g_files_dir[1024] = {0};
/* Cache surface from XComponent callback (may fire before core is dlopen'd). */
static char g_sid[64] = {0};
static int g_sw = 0, g_sh = 0;

static int apply_surface_to_core(void) {
    if (!g_core || !g_sid[0]) return -99;
    int (*core_setSurface)(const char *, int, int) =
        (int (*)(const char *, int, int))dlsym(g_core, "core_setSurface");
    if (!core_setSurface) return -98;
    return core_setSurface(g_sid, g_sw > 0 ? g_sw : 1208, g_sh > 0 ? g_sh : 680);
}

static const char *load_core(void) {
    if (g_core) return NULL;
    g_core = dlopen("libmhgucore.so", RTLD_NOW | RTLD_GLOBAL);
    if (!g_core) { const char *e = dlerror(); LOG("dlopen core failed: %{public}s", e ? e : "?"); return e ? e : "dlopen failed"; }
    return NULL;
}

static napi_value j_start(napi_env env, napi_callback_info info) {
    napi_value out = NULL;
    if (g_started) { napi_create_string_utf8(env, "already started", NAPI_AUTO_LENGTH, &out); return out; }
    size_t argc = 6; napi_value args[6] = {0};
    if (napi_get_cb_info(env, info, &argc, args, NULL, NULL) != napi_ok || argc < 2) {
        napi_create_string_utf8(env, "need start(filesDir,gameDir[,surfaceId,w,h,configDir])", NAPI_AUTO_LENGTH, &out); return out;
    }
    char files[1024] = {0}, game[1024] = {0}, sid[64] = {0}, config[1024] = {0};
    size_t n = 0;
    napi_get_value_string_utf8(env, args[0], files, sizeof(files), &n);
    napi_get_value_string_utf8(env, args[1], game, sizeof(game), &n);
    int sw = 1208, sh = 680;
    if (argc >= 5) {
        napi_get_value_string_utf8(env, args[2], sid, sizeof(sid), &n);
        napi_get_value_int32(env, args[3], &sw);
        napi_get_value_int32(env, args[4], &sh);
    }
    if (argc >= 6) napi_get_value_string_utf8(env, args[5], config, sizeof(config), &n);
    snprintf(g_files_dir, sizeof(g_files_dir), "%s", files);
    { FILE *df = fopen("/data/storage/el2/base/haps/entry/files/stub_start.log", "a");
      if (df) { fprintf(df, "j_start argc=%zu files=%s game=%s sid=%s sw=%d sh=%d\n", argc, files, game, sid, sw, sh); fclose(df); } }
    if (sid[0]) { snprintf(g_sid, sizeof(g_sid), "%s", sid); g_sw = sw; g_sh = sh; }
    const char *err = load_core();
    if (err) { napi_create_string_utf8(env, err, NAPI_AUTO_LENGTH, &out); return out; }
    int sr = apply_surface_to_core();
    { FILE *df = fopen("/data/storage/el2/base/haps/entry/files/apply_surface.log", "a");
      if (df) { fprintf(df, "apply_surface sid=%s sw=%d sh=%d rc=%d\n", g_sid, g_sw, g_sh, sr); fclose(df); } }
    int (*core_start)(const char *, const char *, const char *) =
        (int (*)(const char *, const char *, const char *))dlsym(g_core, "core_start");
    if (!core_start) { napi_create_string_utf8(env, "core_start not found", NAPI_AUTO_LENGTH, &out); return out; }
    /* Set the XComponent surface synchronously before main() reaches SDL_CreateWindow. */
    if (sid[0]) {
        int (*core_setSurface)(const char *, int, int) =
            (int (*)(const char *, int, int))dlsym(g_core, "core_setSurface");
        if (core_setSurface) core_setSurface(sid, sw, sh);
    }
    int rc = core_start(files, game, config);
    g_started = 1;
    char res[256]; snprintf(res, sizeof(res), "core_start rc=%d", rc);
    napi_create_string_utf8(env, res, NAPI_AUTO_LENGTH, &out);
    return out;
}

static napi_value j_isStarted(napi_env env, napi_callback_info) {
    napi_value out = NULL; napi_get_boolean(env, g_started != 0, &out); return out;
}
// cloud: j_cloud(action, s1, s2, s3) -> number; action 0=test 1=upload 2=download 3=list
static napi_value j_cloud(napi_env env, napi_callback_info info) {
    napi_value out = NULL; int rc = -1;
    if (g_core) {
        size_t argc = 4; napi_value a[4] = {0};
        if (napi_get_cb_info(env, info, &argc, a, NULL, NULL) == napi_ok && argc >= 3) {
            int action = 0; napi_get_value_int32(env, a[0], &action);
            char s1[512] = {0}, s2[1024] = {0}, s3[1024] = {0}; size_t n = 0;
            napi_get_value_string_utf8(env, a[1], s1, sizeof(s1), &n);
            napi_get_value_string_utf8(env, a[2], s2, sizeof(s2), &n);
            if (argc >= 4) napi_get_value_string_utf8(env, a[3], s3, sizeof(s3), &n);
            if (action == 0) {
                int (*fn)(const char *, const char *) = (int (*)(const char *, const char *))dlsym(g_core, "core_cloudTest");
                if (fn) rc = fn(s1, s2);
            } else if (action == 1) {
                int (*fn)(const char *, const char *, const char *, const char *) =
                    (int (*)(const char *, const char *, const char *, const char *))dlsym(g_core, "core_cloudUpload");
                if (fn) rc = fn(s1, s2, s3, "system");
            } else if (action == 2) {
                int (*fn)(const char *, const char *, const char *, const char *) =
                    (int (*)(const char *, const char *, const char *, const char *))dlsym(g_core, "core_cloudDownload");
                if (fn) rc = fn(s1, s2, s3, s3);
            } else if (action == 3) {
                int (*fn)(const char *, const char *, char *, int) =
                    (int (*)(const char *, const char *, char *, int))dlsym(g_core, "core_cloudList");
                if (fn) {
                    char list[8192] = {0};
                    rc = fn(s1, s2, list, sizeof(list));
                    napi_create_string_utf8(env, list, NAPI_AUTO_LENGTH, &out);
                    return out;
                }
            }
        }
    }
    napi_create_int32(env, rc, &out); return out;
}

static napi_value j_setEnv(napi_env env, napi_callback_info info) {
    napi_value out = NULL; int rc = -1;
    const char *err = load_core();
    (void) err;
    if (g_core) {
        int (*fn)(const char *, const char *) = (int (*)(const char *, const char *))dlsym(g_core, "core_setEnv");
        if (fn) {
            size_t argc = 2; napi_value a[2] = {0};
            if (napi_get_cb_info(env, info, &argc, a, NULL, NULL) == napi_ok && argc >= 2) {
                char k[128] = {0}, v[512] = {0}; size_t n = 0;
                napi_get_value_string_utf8(env, a[0], k, sizeof(k), &n);
                napi_get_value_string_utf8(env, a[1], v, sizeof(v), &n);
                rc = fn(k, v);
            }
        }
    }
    napi_create_int32(env, rc, &out); return out;
}

static napi_value j_isTextInput(napi_env env, napi_callback_info info) {
    napi_value out = NULL; int rc = 0;
    if (g_core) { int (*fn)(void) = (int (*)(void))dlsym(g_core, "core_isTextInput"); if (fn) rc = fn(); }
    napi_create_int32(env, rc, &out); return out;
}

static napi_value j_textInput(napi_env env, napi_callback_info info) {
    napi_value out = NULL; int rc = -1;
    if (g_core) {
        int (*fn)(const char *, int) = (int (*)(const char *, int))dlsym(g_core, "core_textInput");
        if (fn) {
            size_t argc = 2; napi_value a[2] = {0};
            if (napi_get_cb_info(env, info, &argc, a, NULL, NULL) == napi_ok && argc >= 2) {
                char txt[512] = {0}; size_t n = 0; int act = 0;
                napi_get_value_string_utf8(env, a[0], txt, sizeof(txt), &n);
                napi_get_value_int32(env, a[1], &act);
                rc = fn(txt, act);
            }
        }
    }
    napi_create_int32(env, rc, &out); return out;
}

static napi_value j_toggleMenu(napi_env env, napi_callback_info info) {
    napi_value out = NULL;
    int rc = -1;
    if (g_core) {
        int (*fn)(void) = (int (*)(void))dlsym(g_core, "core_toggleMenu");
        if (fn) rc = fn();
    } else { const char *e = load_core(); (void)e; }
    napi_create_int32(env, rc, &out);
    return out;
}

static napi_value j_ime(napi_env env, napi_callback_info info) {
    napi_value out = NULL; int rc = -1;
    if (g_core) {
        size_t argc = 1; napi_value a[1] = {0};
        int start = 0;
        if (napi_get_cb_info(env, info, &argc, a, NULL, NULL) == napi_ok && argc >= 1)
            napi_get_value_int32(env, a[0], &start);
        const char *sym = start ? "core_imeStart" : "core_imeStop";
        int (*fn)(void) = (int (*)(void))dlsym(g_core, sym);
        if (fn) rc = fn();
    }
    napi_create_int32(env, rc, &out); return out;
}

static napi_value j_probe(napi_env env, napi_callback_info info) {
    napi_value out = NULL; int rc = -1;
    /* The UI probes before the game starts, so the core library may not be loaded yet:
       load it here, otherwise every launch reports "not in the sandbox" and asks again. */
    if (!g_core) { const char *e0 = load_core(); (void)e0; }
    if (g_core) {
        int (*fn)(const char *) = (int (*)(const char *))dlsym(g_core, "core_probe");
        if (fn) {
            size_t argc = 1; napi_value a[1] = {0};
            if (napi_get_cb_info(env, info, &argc, a, NULL, NULL) == napi_ok && argc >= 1) {
                char dir[1200] = {0}; size_t n = 0;
                napi_get_value_string_utf8(env, a[0], dir, sizeof(dir), &n);
                rc = fn(dir);
            }
        }
    }
    napi_create_int32(env, rc, &out); return out;
}

static napi_value j_gamepad(napi_env env, napi_callback_info info) {
    napi_value out = NULL; int rc = -1;
    if (g_core) {
        int (*fn)(int, int, int) = (int (*)(int, int, int))dlsym(g_core, "core_gamepad");
        if (fn) {
            size_t argc = 3; napi_value a[3] = {0};
            if (napi_get_cb_info(env, info, &argc, a, NULL, NULL) == napi_ok && argc >= 3) {
                int action = 0, idx = 0, val = 0;
                napi_get_value_int32(env, a[0], &action);
                napi_get_value_int32(env, a[1], &idx);
                napi_get_value_int32(env, a[2], &val);
                rc = fn(action, idx, val);
            }
        }
    }
    napi_create_int32(env, rc, &out); return out;
}

static napi_value j_setTouch(napi_env env, napi_callback_info info) {
    napi_value out = NULL;
    int rc = -1;
    if (g_core) {
        int (*core_touch)(int, float, float, int) =
            (int (*)(int, float, float, int))dlsym(g_core, "core_touch");
        if (!core_touch) core_touch = (int (*)(int, float, float, int))dlsym(g_core, "_Z10core_touchiFFi");
        if (core_touch) {
            size_t argc = 4; napi_value a[4] = {0};
            if (napi_get_cb_info(env, info, &argc, a, NULL, NULL) == napi_ok && argc >= 4) {
                int action = 0, id = 0; double nx = 0, ny = 0;
                napi_get_value_int32(env, a[0], &action);
                napi_get_value_double(env, a[1], &nx);
                napi_get_value_double(env, a[2], &ny);
                napi_get_value_int32(env, a[3], &id);
                rc = core_touch(action, (float)nx, (float)ny, id);
            }
        }
    } else { const char *e = load_core(); (void)e; }
    napi_create_int32(env, rc, &out);
    return out;
}

static napi_value j_setSurface(napi_env env, napi_callback_info info) {
    napi_value out = NULL;
    int rc = -1;
    if (g_core) {
        int (*core_setSurface)(const char *, int, int) =
            (int (*)(const char *, int, int))dlsym(g_core, "core_setSurface");
        if (core_setSurface) {
            size_t argc = 3; napi_value args[3] = {0};
            if (napi_get_cb_info(env, info, &argc, args, NULL, NULL) == napi_ok && argc >= 3) {
                char sid[64] = {0}; size_t n = 0;
                napi_get_value_string_utf8(env, args[0], sid, sizeof(sid), &n);
                int w = 0, h = 0;
                napi_get_value_int32(env, args[1], &w);
                napi_get_value_int32(env, args[2], &h);
                rc = core_setSurface(sid, w, h);
            }
        }
    } else {
        /* cache values; applied once core is loaded (in start) */
        size_t argc = 3; napi_value a[3] = {0};
        if (napi_get_cb_info(env, info, &argc, a, NULL, NULL) == napi_ok && argc >= 3) {
            size_t m = 0; napi_get_value_string_utf8(env, a[0], g_sid, sizeof(g_sid), &m);
            napi_get_value_int32(env, a[1], &g_sw); napi_get_value_int32(env, a[2], &g_sh);
            rc = 0;
        }
    }
    napi_create_int32(env, rc, &out);
    return out;
}
static napi_value j_getLog(napi_env env, napi_callback_info info) {
    napi_value out = NULL;
    size_t argc = 1; napi_value args[1] = {0};
    if (napi_get_cb_info(env, info, &argc, args, NULL, NULL) == napi_ok && argc >= 1) {
        char fd[1024] = {0}; size_t m = 0;
        napi_get_value_string_utf8(env, args[0], fd, sizeof(fd), &m);
        if (fd[0]) snprintf(g_files_dir, sizeof(g_files_dir), "%s", fd);
    }
    // 直接从 filesDir/mhgu.log 读，即使 core 崩溃/未加载也能导出崩溃前日志
    if (g_files_dir[0]) {
        char path[1200];
        snprintf(path, sizeof(path), "%s/mhgu.log", g_files_dir);
        FILE *f = fopen(path, "rb");
        if (f) {
            fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
            if (sz < 0) sz = 0; if (sz > 2 * 1024 * 1024) sz = 2 * 1024 * 1024;
            char *buf = (char *)malloc((size_t)sz + 1);
            if (buf) {
                size_t got = fread(buf, 1, (size_t)sz, f); buf[got] = 0;
                napi_create_string_utf8(env, buf, got, &out);
                free(buf); fclose(f); return out;
            }
            fclose(f);
        }
    }
    if (g_core) {
        const char *(*core_getlog)(void) = (const char *(*)(void))dlsym(g_core, "core_getlog");
        if (core_getlog) { const char *s = core_getlog(); napi_create_string_utf8(env, s ? s : "", NAPI_AUTO_LENGTH, &out); return out; }
    }
    napi_create_string_utf8(env, "(no log; start first)", NAPI_AUTO_LENGTH, &out);
    return out;
}

static napi_value Init(napi_env env, napi_value exports) {
    napi_property_descriptor d[] = {
        {"start", NULL, j_start, NULL, NULL, NULL, napi_default, NULL},
        {"isStarted", NULL, j_isStarted, NULL, NULL, NULL, napi_default, NULL},
        {"setSurface", NULL, j_setSurface, NULL, NULL, NULL, napi_default, NULL},
        {"setTouch", NULL, j_setTouch, NULL, NULL, NULL, napi_default, NULL},
        {"gamepad", NULL, j_gamepad, NULL, NULL, NULL, napi_default, NULL},
        {"ime", NULL, j_ime, NULL, NULL, NULL, napi_default, NULL},
        {"probe", NULL, j_probe, NULL, NULL, NULL, napi_default, NULL},
        {"toggleMenu", NULL, j_toggleMenu, NULL, NULL, NULL, napi_default, NULL},
        {"isTextInput", NULL, j_isTextInput, NULL, NULL, NULL, napi_default, NULL},
        {"setEnv", NULL, j_setEnv, NULL, NULL, NULL, napi_default, NULL},
        {"textInput", NULL, j_textInput, NULL, NULL, NULL, napi_default, NULL},
        {"cloud", NULL, j_cloud, NULL, NULL, NULL, napi_default, NULL},
        {"getLog", NULL, j_getLog, NULL, NULL, NULL, napi_default, NULL},
    };
    napi_define_properties(env, exports, sizeof(d) / sizeof(d[0]), d);
    return exports;
}
static napi_module mod = {1, 0, NULL, Init, "mhgu", NULL, {0}};
extern "C" __attribute__((constructor)) void reg(void) { napi_module_register(&mod); }
