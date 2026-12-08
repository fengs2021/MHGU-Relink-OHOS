// SPDX-License-Identifier: MIT
// The portable save slot (runtime/save_layout.h). It is deliberately small: the game only needs one directory,
// and the old layout is kept as-is so a failed migration can always fall back to it.
#include "save_layout.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef _WIN32
#include <windows.h>
#include <io.h>
#define fileno _fileno
#endif

#include "rt.h"

#define SAVE_SIZE 5159100
#define MARK_AT   0x14
#define MARKER    ".layout-v1"

static const unsigned char save_mark[4] = {0x74, 0xee, 0xb2, 0x36};
static char g_saves[1100];

static bool is_dir(const char *p) {
    struct stat st;
    return stat(p, &st) == 0 && (st.st_mode & S_IFDIR);
}

static void mkdirs(const char *path) {
    char tmp[1100];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (char *q = tmp + 1; *q; q++)
        if (*q == '/' || *q == '\\') {
            char c = *q;
            *q = 0;
            mkdir(tmp, 0755);
            *q = c;
        }
    mkdir(tmp, 0755);
}

static bool is_save(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0 || st.st_size != SAVE_SIZE) return false;
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    unsigned char head[MARK_AT + 4];
    bool ok = fread(head, 1, sizeof head, f) == sizeof head && !memcmp(head + MARK_AT, save_mark, 4);
    fclose(f);
    return ok;
}

static bool copy_checked(const char *from, const char *to) {
    char tmp[1200];
    snprintf(tmp, sizeof tmp, "%s.part", to);
    FILE *in = fopen(from, "rb");
    if (!in) return false;
    FILE *out = fopen(tmp, "wb");
    if (!out) { fclose(in); return false; }
    static char buf[1 << 16];
    bool ok = true;
    for (size_t n; (n = fread(buf, 1, sizeof buf, in)) > 0;)
        if (fwrite(buf, 1, n, out) != n) { ok = false; break; }
    if (ferror(in)) ok = false;
    fclose(in);
    if (fflush(out) || fsync(fileno(out))) ok = false;
    if (fclose(out)) ok = false;
    if (ok) {
        struct stat a, b;
        if (stat(from, &a) != 0 || stat(tmp, &b) != 0 || a.st_size != b.st_size) ok = false;
        if (ok && a.st_size == SAVE_SIZE && !is_save(tmp)) ok = false;
    }
#ifdef _WIN32
    if (ok) ok = MoveFileExA(tmp, to, MOVEFILE_REPLACE_EXISTING) != 0;
#else
    if (ok) ok = rename(tmp, to) == 0;
#endif
    if (!ok) remove(tmp);
    return ok;
}

// Remove the last component of path (in place), accepting / and \.
static void parent(char *path) {
    char *a = strrchr(path, '/'), *b = strrchr(path, '\\');
    char *s = a > b ? a : b;
    if (!s) { path[0] = 0; return; }
    *s = 0;
}

// The app's files folder: MHGU_HOME on Android; on desktop the parent of MHGURecomp (g_save_dir is
// <user>/MHGURecomp/save). save_dir itself is only used for the other mounts.
static bool base_dir(const char *save_dir, char *out, size_t size) {
#if defined(__ANDROID__) || defined(__OHOS__)
    const char *home = getenv("MHGU_HOME");
    if (home && *home) {
        snprintf(out, size, "%s", home);
        return true;
    }
#endif
    char tmp[1100];
    if (snprintf(tmp, sizeof tmp, "%s", save_dir) >= (int)sizeof tmp) return false;
    parent(tmp);  // <home>/MHGURecomp/save -> <home>/MHGURecomp
    if (!tmp[0]) return false;
    parent(tmp);  // -> <home>
    snprintf(out, size, "%s", tmp[0] ? tmp : ".");
    return true;
}

static bool marker_exists(const char *saves) {
    char p[1200];
    snprintf(p, sizeof p, "%s/%s", saves, MARKER);
    return access(p, F_OK) == 0;
}

static void write_marker(const char *saves) {
    char p[1200];
    snprintf(p, sizeof p, "%s/%s", saves, MARKER);
    FILE *f = fopen(p, "wb");
    if (f) {
        fputs("layout=1\n", f);
        fclose(f);
    }
}

void save_layout_init(const char *save_dir, bool custom) {
    g_saves[0] = 0;
    if (custom || getenv("MHGU_SAVE_DIR")) return;
    char base[1100], saves[1200];
    if (!save_dir || !*save_dir || !base_dir(save_dir, base, sizeof base)) return;
    snprintf(saves, sizeof saves, "%s/Saves", base);
    mkdirs(saves);
    if (!is_dir(saves)) {
        LOG("[save layout] can't make %s: the old save folder stays in use\n", saves);
        return;
    }
    snprintf(g_saves, sizeof g_saves, "%s", saves);
    char old[1200], src[1200], dst[1200];
    snprintf(old, sizeof old, "%s/save_0", save_dir);
    snprintf(src, sizeof src, "%s/system", old);
    snprintf(dst, sizeof dst, "%s/system", saves);
    if (marker_exists(saves) || is_save(dst)) {
        if (!marker_exists(saves)) write_marker(saves);
        LOG("[save layout] save slot %s\n", saves);
        return;
    }
    if (!is_save(src)) {
        write_marker(saves);
        LOG("[save layout] save slot %s (no old save to move)\n", saves);
        return;
    }
    if (!copy_checked(src, dst)) {
        g_saves[0] = 0;
        LOG("[save layout] couldn't copy the old save to %s: it stays in %s\n", saves, old);
        return;
    }
    char srcb[1200], dstb[1200];
    snprintf(srcb, sizeof srcb, "%s/system_backup", old);
    snprintf(dstb, sizeof dstb, "%s/system_backup", saves);
    if (is_save(srcb)) copy_checked(srcb, dstb);
    write_marker(saves);
    LOG("[save layout] moved the save from %s to %s (the old files stay)\n", old, saves);
}

void save_layout_slot(const char *sub, char *out, size_t size) {
    if (g_saves[0] && !strcmp(sub, "save_0")) {
        snprintf(out, size, "%s", g_saves);
        return;
    }
    snprintf(out, size, "%s/%s", g_save_dir, sub);
}

void save_layout_apply_cloud(void) {
    char slot[1200], pending[1300], system[1300], keep[1300];
    save_layout_slot("save_0", slot, sizeof slot);
    snprintf(pending, sizeof pending, "%s/.cloud-pending", slot);
    if (access(pending, F_OK) != 0) return;
    if (!is_save(pending)) {
        LOG("[save layout] cloud pending file is not a valid save; left in %s\n", pending);
        return;
    }
    snprintf(system, sizeof system, "%s/system", slot);
    snprintf(keep, sizeof keep, "%s/system.cloud-before", slot);
    if (is_save(system)) {
        if (!copy_checked(system, keep)) {
            LOG("[save layout] couldn't back up the current save; cloud restore not applied\n");
            return;
        }
    }
    if (!copy_checked(pending, system)) {
        LOG("[save layout] cloud restore failed; the current save is unchanged\n");
        return;
    }
    remove(pending);
    LOG("[save layout] applied the cloud save from %s\n", pending);
}

const char *save_layout_saves(void) { return g_saves[0] ? g_saves : ""; }
