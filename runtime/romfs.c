// Virtual RomFS image (romfs.h). Layout as a real image: a 0x50-byte header, file data from 0x200 (each file
// 16-byte aligned), then the directory hash table, directory entries, file hash table and file entries. The game's
// RomFS code walks the tables itself, finding entries by hash, so their order only has to be consistent.
#include "romfs.h"

#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "arcmerge.h"
#include "rt.h"
#include "platform.h"  // plat_list_dir (the multithreaded tree scan)

#define EMPTY 0xFFFFFFFFu
#define DATA_START 0x200u

typedef struct Dir Dir;
typedef struct {
    char *name, *path;  // path: the host file
    char *orig;         // the game's own file, once a mod has replaced it
    uint64_t size, data_off;
    uint32_t off;
    Dir *parent;
    char *rpath;        // path inside the RomFS
    int8_t partial;     // (a mod's archive) arc_partial against the file it replaces, found ahead: 1 yes, 2 no, 0 not yet
} File;
struct Dir {
    char *name;
    bool gone;          // (multithreaded scan) the folder couldn't be listed: pruned at the end
    Dir *parent;
    Dir **dirs;
    File **files;
    int ndirs, nfiles, cdirs, cfiles;
    uint32_t off;
};

static int by_name_dir(const void *a, const void *b) { return strcmp((*(Dir *const *)a)->name, (*(Dir *const *)b)->name); }
static int by_name_file(const void *a, const void *b) { return strcmp((*(File *const *)a)->name, (*(File *const *)b)->name); }

static void add_dir(Dir *d, Dir *c) {
    if (d->ndirs == d->cdirs) d->dirs = realloc(d->dirs, sizeof *d->dirs * (d->cdirs = d->cdirs ? d->cdirs * 2 : 8));
    d->dirs[d->ndirs++] = c;
    c->parent = d;
}
static void add_file(Dir *d, File *f) {
    if (d->nfiles == d->cfiles) d->files = realloc(d->files, sizeof *d->files * (d->cfiles = d->cfiles ? d->cfiles * 2 : 16));
    d->files[d->nfiles++] = f;
    f->parent = d;
}

// The mods' progress for the loading indicator (romfs_mods_progress): their files found while the folders are read,
// then those applied of all of them. A big mod's first start can take a while (each archive it replaces is compared
// with the game's, files nothing has read since they were unpacked), with the window showing nothing else.
enum { MODS_IDLE, MODS_READING, MODS_APPLYING };
static atomic_int g_mods_phase, g_mods_done, g_mods_total;
static int g_arcs_compared, g_arcs_merged;  // (this mod's, for the log)

bool romfs_mods_progress(int *done, int *total) {
    int phase = atomic_load(&g_mods_phase);
    if (phase == MODS_IDLE) return false;
    if (done) *done = atomic_load(&g_mods_done);
    if (total) *total = phase == MODS_APPLYING ? atomic_load(&g_mods_total) : 0;
    return true;
}

static void free_tree(Dir *d);  // (defined below, with the index cache)
// ---- the folder tree, read by several threads at once (upstream c0c33f28) ----
// One folder walked at a time used to list it and stat each file by its whole path: on the OHOS
// file service (and Android's FUSE) each of those is a round trip, which answers several at once.
// A job is one folder: its worker lists it (plat_list_dir) and adds its files and folders (each a
// new job) to that folder's own lists, so no two threads touch one Dir. A folder that can't be
// listed is pruned at the end, and so is one deeper than 32. sort_tree orders by name afterwards.
//   MHGU_SCAN_THREADS=<n>  (tests) how many threads list the folders, 1 to 32 (default 8)
static void sort_tree(Dir *d);  // (defined below, next to the cache rebuild)

#define SCAN_THREADS 8
static int scan_threads(void) {
    static int n;
    if (!n) {
        const char *e = getenv("MHGU_SCAN_THREADS");
        n = !e ? SCAN_THREADS : atoi(e) <= 1 ? 1 : atoi(e) > 32 ? 32 : atoi(e);
    }
    return n;
}
typedef struct ScanJob { Dir *dir; char *path; int depth; struct ScanJob *next; } ScanJob;
typedef struct {
    pthread_mutex_t lock;
    pthread_cond_t cond;
    ScanJob *head;
    int busy;  // (folders being listed: they may still add jobs)
} ScanQueue;
typedef struct { ScanQueue *q; ScanJob *j; } ScanAt;

static void scan_push(ScanQueue *q, Dir *dir, char *path, int depth) {
    ScanJob *j = malloc(sizeof *j);
    j->dir = dir, j->path = path, j->depth = depth;
    pthread_mutex_lock(&q->lock);
    j->next = q->head, q->head = j;
    pthread_cond_signal(&q->cond);
    pthread_mutex_unlock(&q->lock);
}

static char *path_join(const char *dir, const char *name) {
    size_t n = strlen(dir) + strlen(name) + 2;
    char *p = malloc(n);
    snprintf(p, n, "%s/%s", dir, name);
    return p;
}

static void scan_entry(const char *name, int kind, uint64_t size, int64_t mtime, void *arg) {
    (void)mtime;
    ScanAt *at = arg;
    if (name[0] == '.') return;
    if (kind == PLAT_ENT_DIR) {
        if (at->j->depth + 1 > 32) return;
        Dir *c = calloc(1, sizeof *c);
        c->name = strdup(name);
        add_dir(at->j->dir, c);
        scan_push(at->q, c, path_join(at->j->path, name), at->j->depth + 1);
    } else if (kind == PLAT_ENT_FILE) {
        File *f = calloc(1, sizeof *f);
        f->name = strdup(name), f->path = path_join(at->j->path, name), f->size = size;
        add_file(at->j->dir, f);
        if (atomic_load(&g_mods_phase) == MODS_READING) atomic_fetch_add(&g_mods_done, 1);
    }
}

static void *scan_worker(void *arg) {
    ScanQueue *q = arg;
    for (;;) {
        pthread_mutex_lock(&q->lock);
        while (!q->head && q->busy) pthread_cond_wait(&q->cond, &q->lock);
        ScanJob *j = q->head;
        if (!j) {  // (nothing queued and nobody listing: the tree is whole)
            pthread_cond_broadcast(&q->cond);
            pthread_mutex_unlock(&q->lock);
            return NULL;
        }
        q->head = j->next;
        q->busy++;
        pthread_mutex_unlock(&q->lock);
        ScanAt at = {q, j};
        if (!plat_list_dir(j->path, scan_entry, &at)) j->dir->gone = true;
        free(j->path), free(j);
        pthread_mutex_lock(&q->lock);
        if (!--q->busy && !q->head) pthread_cond_broadcast(&q->cond);
        pthread_mutex_unlock(&q->lock);
    }
}

static void prune_gone(Dir *d) {  // (the folders that couldn't be listed: out, as if never found)
    int k = 0;
    for (int i = 0; i < d->ndirs; i++) {
        if (d->dirs[i]->gone) free_tree(d->dirs[i]);
        else prune_gone(d->dirs[i]), d->dirs[k++] = d->dirs[i];
    }
    d->ndirs = k;
}

// Same call shape as the old single-threaded scan(path, name, depth): the tree of path, named name.
static Dir *scan(const char *path, const char *name, int depth) {
    Dir *root = calloc(1, sizeof *root);
    root->name = strdup(name);
    ScanQueue q = {.head = NULL, .busy = 0};
    pthread_mutex_init(&q.lock, NULL);
    pthread_cond_init(&q.cond, NULL);
    scan_push(&q, root, strdup(path), depth);
    pthread_t th[31];
    int nt = 0;
    for (; nt < scan_threads() - 1 && pthread_create(&th[nt], NULL, scan_worker, &q) == 0; nt++) {}
    scan_worker(&q);  // (this thread too, and alone when no thread could start)
    for (int i = 0; i < nt; i++) pthread_join(th[i], NULL);
    pthread_cond_destroy(&q.cond);
    pthread_mutex_destroy(&q.lock);
    if (root->gone) { free_tree(root); return NULL; }
    prune_gone(root);
    sort_tree(root);  // the parallel listing arrives in completion order: everything expects name order
    return root;
}


// ---- directory index cache -------------------------------------------------
// A read-through directory walk costs one IPC per entry on OHOS when the game's
// folder is the player's own (not the app sandbox): 35k files took ~89 s, enough
// to look like a hang. The walk's result is therefore cached: a flat list of
// "<path>\t<size>" lines plus a fingerprint of the base folder. A later start
// rebuilds the tree from that file in well under a second and only falls back to
// the real walk when the folder changed or the cache is missing/corrupt.
static int tree_files(const Dir *d);
static void free_tree(Dir *d);
#define ROMFS_IDX_MAGIC "MHGUROMIDX2"

static void index_path(char *out, size_t size) {
    const char *home = getenv("MHGU_HOME");
    snprintf(out, size, "%s/romfs_index.cache", (home && *home) ? home : ".");
}

// Fingerprint: the base folder's own identity and mtime (files added/removed/replaced
// inside it bump the mtime; a different folder is a different inode).
static void index_fingerprint(const char *base, uint64_t *ino, uint64_t *mt, uint64_t *sz) {
    struct stat st;
    *ino = *mt = *sz = 0;
    if (stat(base, &st) != 0) return;
    *ino = (uint64_t)st.st_ino;
    *mt = (uint64_t)st.st_mtime;
    *sz = (uint64_t)st.st_size;
}

// Insert "<a>/<b>/<c>" (relative to the RomFS root) with its size.
static void index_insert(Dir *root, const char *rpath, uint64_t size) {
    char buf[1200];
    snprintf(buf, sizeof buf, "%s", rpath);
    Dir *d = root;
    char *p = buf;
    for (;;) {
        char *slash = strchr(p, '/');
        if (!slash) break;              // last segment: the file itself
        *slash = 0;
        Dir *c = NULL;
        for (int i = 0; i < d->ndirs; i++)
            if (!strcmp(d->dirs[i]->name, p)) { c = d->dirs[i]; break; }
        if (!c) { c = calloc(1, sizeof *c); c->name = strdup(p); add_dir(d, c); }
        d = c;
        p = slash + 1;
    }
    Dir *parent = d;
    File *f = calloc(1, sizeof *f);
    f->name = strdup(p);
    f->rpath = strdup(rpath);
    f->size = size;
    add_file(parent, f);
    // path/orig stay NULL here: they are filled in with the base dir below.
}

// Load the cached tree. NULL when absent, stale or unreadable.
static Dir *index_load(const char *base) {
    char path[1200];
    index_path(path, sizeof path);
    FILE *f = fopen(path, "r");
    if (!f) return NULL;
    char magic[32] = {0};
    uint64_t ino = 0, mt = 0, sz = 0;
    char cached_base[1200] = {0};
    if (fscanf(f, "%31s %llu %llu %llu", magic, (unsigned long long *)&ino,
               (unsigned long long *)&mt, (unsigned long long *)&sz) != 4) {
        fclose(f); return NULL;
    }
    if (!fgets(cached_base, sizeof cached_base, f)) { fclose(f); return NULL; }
    cached_base[strcspn(cached_base, "\r\n")] = 0;
    if (strcmp(magic, ROMFS_IDX_MAGIC) || strcmp(cached_base, base)) {
        LOG("[romfs] index: base folder changed, walking instead\n");
        fclose(f); return NULL;
    }
    uint64_t cino, cmt, csz;
    index_fingerprint(base, &cino, &cmt, &csz);
    if (cino != ino || cmt != mt || csz != sz) {
        LOG("[romfs] index: folder changed (mtime), walking instead\n");
        fclose(f); return NULL;
    }
    Dir *root = calloc(1, sizeof *root);
    root->name = strdup("");
    char line[1400];
    int n = 0;
    int declared = -1;
    while (fgets(line, sizeof line, f)) {
        if (!strncmp(line, "END ", 4)) { declared = atoi(line + 4); continue; }
        char *tab = strchr(line, '\t');
        if (!tab) continue;
        *tab = 0;
        uint64_t fsize = strtoull(tab + 1, NULL, 10);
        line[strcspn(line, "\r\n")] = 0;
        if (line[0]) { index_insert(root, line, fsize); n++; }
    }
    fclose(f);
    if (declared < 0 || declared != n) {
        LOG("[romfs] index: incomplete (%d of %d), walking instead\n", n, declared);
        free_tree(root);
        return NULL;
    }
    // The flat cache stores the RomFS-relative path: build the host path from it
    // (cf->name alone would lose the parent folders).
    {
        Dir *stack[4096]; int sp = 0; stack[sp++] = root;
        while (sp) {
            Dir *d = stack[--sp];
            for (int i = 0; i < d->nfiles; i++) {
                File *cf = d->files[i];
                size_t l = strlen(base) + strlen(cf->rpath) + 2;
                cf->path = malloc(l);
                snprintf(cf->path, l, "%s/%s", base, cf->rpath);
            }
            for (int i = 0; i < d->ndirs; i++) if (sp < 4096) stack[sp++] = d->dirs[i];
        }
    }
    LOG("[romfs] index hit: %d files from cache\n", n);
    return root;
}

static void index_write_tree(FILE *f, const Dir *d, const char *prefix) {
    for (int i = 0; i < d->nfiles; i++) {
        const File *cf = d->files[i];
        if (prefix[0]) fprintf(f, "%s/%s\t%llu\n", prefix, cf->name, (unsigned long long)cf->size);
        else fprintf(f, "%s\t%llu\n", cf->name, (unsigned long long)cf->size);
    }
    for (int i = 0; i < d->ndirs; i++) {
        const Dir *c = d->dirs[i];
        char next[1200];
        if (prefix[0]) snprintf(next, sizeof next, "%s/%s", prefix, c->name);
        else snprintf(next, sizeof next, "%s", c->name);
        index_write_tree(f, c, next);
    }
}

static void index_save(const char *base, const Dir *root) {
    char path[1200];
    index_path(path, sizeof path);
    char tmp[1300];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    uint64_t ino, mt, sz;
    index_fingerprint(base, &ino, &mt, &sz);
    fprintf(f, "%s\n%llu %llu %llu\n%s\n", ROMFS_IDX_MAGIC,
            (unsigned long long)ino, (unsigned long long)mt, (unsigned long long)sz, base);
    index_write_tree(f, root, "");
    /* A completion marker: a cache cut short (the walk failed mid-way, the process was
       killed) would otherwise load as a valid but incomplete tree and the game would
       fail to find resources — the black screen seen earlier. */
    fprintf(f, "END %d\n", tree_files(root));
    if (fclose(f) == 0) rename(tmp, path);
    else unlink(tmp);
}

// The walk, cached.
static Dir *scan_cached(const char *base_dir) {
    /* MHGU_ROMFS_INDEX=0 disables the cache. It is on by default, but a cache written by
       an older build (or during a partially-copied romfs) can describe a tree that does
       not match the files on disk, which shows up as the game hanging on a black screen. */
    if (getenv("MHGU_ROMFS_INDEX") && !strcmp(getenv("MHGU_ROMFS_INDEX"), "0")) {
        uint64_t t0 = plat_now_ns();
        Dir *r0 = scan(base_dir, "", 0);
        LOG("[boot] romfs walked (index off): %d files in %.3f s\n", r0 ? tree_files(r0) : 0, (plat_now_ns() - t0) / 1e9);
        return r0;
    }
    uint64_t t = plat_now_ns();
    Dir *root = index_load(base_dir);
    if (root) {
        LOG("[boot] romfs index cached: %d files in %.3f s\n", tree_files(root), (plat_now_ns() - t) / 1e9);
        return root;
    }
    t = plat_now_ns();
    root = scan(base_dir, "", 0);
    if (root) {
        LOG("[boot] romfs directory walked: %d files in %.3f s\n", tree_files(root), (plat_now_ns() - t) / 1e9);
        // Fill the host paths the flat cache omits, then store it for next time.
        // (scan() already set path/orig; nothing to backfill)
        index_save(base_dir, root);
    }
    return root;
}

static Dir *prepared_root;
static char *prepared_path;

static int tree_files(const Dir *d) {
    int n = d->nfiles;
    for (int i = 0; i < d->ndirs; i++) n += tree_files(d->dirs[i]);
    return n;
}

static void free_tree(Dir *d) {
    if (!d) return;
    for (int i = 0; i < d->ndirs; i++) free_tree(d->dirs[i]);
    for (int i = 0; i < d->nfiles; i++) {
        File *f = d->files[i];
        free(f->name); free(f->path); free(f->orig); free(f->rpath); free(f);
    }
    free(d->name); free(d->dirs); free(d->files); free(d);
}

int romfs_prepare_base(const char *base_dir) {
    free_tree(prepared_root);
    free(prepared_path);
    uint64_t t = plat_now_ns();
    prepared_root = scan_cached(base_dir);
    prepared_path = prepared_root ? strdup(base_dir) : NULL;
    int n = prepared_root ? tree_files(prepared_root) : 0;
    LOG("[boot] base romfs: %d files scanned once in %.3f s\n", n, (plat_now_ns() - t) / 1e9);
    return n;
}

static bool is_arc(const char *name) {
    size_t nl = strlen(name);
    return nl > 4 && !strcasecmp(name + nl - 4, ".arc");
}

// Each archive a mod replaces is checked against the game's first (arc_partial: both entry tables). On a first start
// that's ~4 ms a file, nearly all of it the virus scanner looking at a file nothing opened before (Windows Defender,
// which remembers it after), against 0.05 ms once it has: 70 s for the HD mod's 7665 archives, one at a time. The
// checks don't depend on each other, so they're all made ahead on a few threads (the scanner takes them in parallel:
// ~10x with 16, worse again with 64), and merge() reads the answers. (Merging two mods' archives stays in order.)
typedef struct { const char *orig; File *f; } Check;
typedef struct { Check *c; int n, cap; atomic_int next; } Checks;

static void find_checks(Dir *dst, Dir *src, Checks *cs) {  // (merge()'s matching: the archives it will ask about)
    for (int i = 0; i < src->nfiles; i++) {
        File *f = src->files[i];
        if (!is_arc(f->name)) continue;
        for (int k = 0; k < dst->nfiles; k++) {
            File *d = dst->files[k];
            if (strcasecmp(d->name, f->name)) continue;
            if (!d->orig) {
                if (cs->n == cs->cap) cs->c = realloc(cs->c, sizeof *cs->c * (cs->cap = cs->cap ? cs->cap * 2 : 256));
                cs->c[cs->n++] = (Check){d->path, f};
            }
            break;
        }
    }
    for (int i = 0; i < src->ndirs; i++)
        for (int k = 0; k < dst->ndirs; k++)  // (a folder the game hasn't: nothing in it to compare)
            if (!strcasecmp(dst->dirs[k]->name, src->dirs[i]->name)) { find_checks(dst->dirs[k], src->dirs[i], cs); break; }
}

static void *check_thread(void *arg) {
    Checks *cs = arg;
    for (int i; (i = atomic_fetch_add(&cs->next, 1)) < cs->n;) {
        cs->c[i].f->partial = arc_partial(cs->c[i].orig, cs->c[i].f->path) ? 1 : 2;
        atomic_fetch_add(&g_mods_done, 1);  // (its file's count: merge() doesn't add it again)
    }
    return NULL;
}

static void check_ahead(Dir *dst, Dir *src) {
    Checks cs = {0};
    find_checks(dst, src, &cs);
    pthread_t th[16];
    int nt = 0;
    if (cs.n >= 32)  // (a few: not worth the threads)
        for (; nt < 16 && pthread_create(&th[nt], NULL, check_thread, &cs) == 0; nt++) {}
    check_thread(&cs);  // (this thread too, and alone when no thread could start)
    for (int i = 0; i < nt; i++) pthread_join(th[i], NULL);
    free(cs.c);
}

// overlay `src` onto `dst`: its files replace or join dst's, its folders merge. Names match in any case (a mod's
// nativenx/ is the game's nativeNX/: Windows doesn't tell them apart either); the game's own spelling stays.
static int merge(Dir *dst, Dir *src) {
    int changed = 0;
    for (int i = 0; i < src->nfiles; i++) {
        File *f = src->files[i];
        if (!f->partial) atomic_fetch_add(&g_mods_done, 1);
        int k = 0;
        while (k < dst->nfiles && strcasecmp(dst->files[k]->name, f->name)) k++;
        if (k < dst->nfiles) {
            File *d = dst->files[k];
            char merged[1200];
            // (two mods' archives: both's changes. One with only some of the game's entries: those over the rest)
            bool arc = is_arc(f->name);
            if (arc && !d->orig) g_arcs_compared++;
            if (arc && (d->orig || (f->partial ? f->partial == 1 : arc_partial(d->path, f->path))) &&
                arc_merge(d->orig ? d->orig : d->path, d->path, f->path, merged, sizeof merged)) {
                struct stat st;
                if (!stat(merged, &st)) {
                    g_arcs_merged++;
                    if (!d->orig) d->orig = strdup(d->path);
                    free(d->path);
                    d->path = strdup(merged);
                    d->size = (uint64_t)st.st_size;
                    changed++;
                    continue;
                }
            }
            if (!d->orig) d->orig = strdup(d->path);
            free(d->path);
            d->path = strdup(f->path);
            d->size = f->size;
        } else {
            File *n = calloc(1, sizeof *n);
            n->name = strdup(f->name), n->path = strdup(f->path), n->size = f->size;
            add_file(dst, n);
        }
        changed++;
    }
    for (int i = 0; i < src->ndirs; i++) {
        Dir *s = src->dirs[i];
        int k = 0;
        while (k < dst->ndirs && strcasecmp(dst->dirs[k]->name, s->name)) k++;
        if (k == dst->ndirs) {
            Dir *n = calloc(1, sizeof *n);
            n->name = strdup(s->name);
            add_dir(dst, n);
        }
        changed += merge(dst->dirs[k], s);
    }
    return changed;
}

static void sort_tree(Dir *d) {
    if (d->ndirs) qsort(d->dirs, d->ndirs, sizeof *d->dirs, by_name_dir);
    if (d->nfiles) qsort(d->files, d->nfiles, sizeof *d->files, by_name_file);
    for (int i = 0; i < d->ndirs; i++) sort_tree(d->dirs[i]);
}

typedef struct { Dir **dirs; File **files; int nd, nf, cd, cf; } Lists;
static void flatten(Dir *d, Lists *l) {
    for (int i = 0; i < d->nfiles; i++) {
        if (l->nf == l->cf) l->files = realloc(l->files, sizeof *l->files * (l->cf = l->cf ? l->cf * 2 : 256));
        l->files[l->nf++] = d->files[i];
    }
    for (int i = 0; i < d->ndirs; i++) {
        if (l->nd == l->cd) l->dirs = realloc(l->dirs, sizeof *l->dirs * (l->cd = l->cd ? l->cd * 2 : 64));
        l->dirs[l->nd++] = d->dirs[i];
    }
    for (int i = 0; i < d->ndirs; i++) flatten(d->dirs[i], l);
}

static uint32_t name_hash(uint32_t parent, const char *name) {
    uint32_t h = parent ^ 123456789u;
    for (const unsigned char *p = (const unsigned char *)name; *p; p++) h = ((h >> 5) | (h << 27)) ^ *p;
    return h;
}
static uint32_t bucket_count(uint32_t n) {
    if (n < 3) return 3;
    if (n < 19) return n | 1;
    uint32_t c = n;
    while (c % 2 == 0 || c % 3 == 0 || c % 5 == 0 || c % 7 == 0 || c % 11 == 0 || c % 13 == 0 || c % 17 == 0) c++;
    return c;
}
static uint32_t align4(uint32_t x) { return (x + 3) & ~3u; }
static uint64_t align16(uint64_t x) { return (x + 15) & ~15ull; }
static void put32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }
static void put64(uint8_t *p, uint64_t v) { memcpy(p, &v, 8); }

// ------------------------------------------------------------------ the image
// One image: the game's (romfs_*), or a DLC's (romfs_image_*: services/dlc.c)
struct RomfsImage {
    uint8_t hdr[DATA_START];
    uint8_t *tables;          // dir hash, dir meta, file hash, file meta (contiguous)
    uint64_t tables_off, tables_size, size;
    File **files;             // by data offset
    int nfiles;
};
static RomfsImage g_main;

static char *rel_path(File *f) {
    char *parts[40];
    int n = 0;
    for (Dir *d = f->parent; d && d->parent && n < 40; d = d->parent) parts[n++] = d->name;
    size_t len = strlen(f->name) + 1;
    for (int i = 0; i < n; i++) len += strlen(parts[i]) + 1;
    char *s = malloc(len);
    s[0] = 0;
    for (int i = n - 1; i >= 0; i--) { strcat(s, parts[i]); strcat(s, "/"); }
    strcat(s, f->name);
    return s;
}

static bool build(RomfsImage *im, const char *base_dir, const char *const *overlays, int noverlays, bool game) {
    uint64_t started = plat_now_ns();
    Dir *root = NULL;
    if (game && prepared_root) {
        if (!strcmp(base_dir, prepared_path)) root = prepared_root;
        else free_tree(prepared_root);
        prepared_root = NULL;
        free(prepared_path);
        prepared_path = NULL;
    }
    if (!root) root = scan_cached(base_dir);
    if (!root) { LOG("[romfs] cannot read %s\n", base_dir); return false; }
    // The game looks its files up by their exact names, and some dump tools (yuzu's) spell the top folder NativeNX:
    // the image calls it nativeNX whatever its spelling on disk (issue #147; main.c's game_files_problem catches
    // wrong capitals further in)
    for (int i = 0; i < root->ndirs; i++)
        if (!strcasecmp(root->dirs[i]->name, "nativeNX") && strcmp(root->dirs[i]->name, "nativeNX")) {
            LOG("[romfs] the game files' %s folder is used as nativeNX\n", root->dirs[i]->name);
            free(root->dirs[i]->name);
            root->dirs[i]->name = strdup("nativeNX");
        }
    // The mods' folders all read first (the indicator's total), then layered in order
    uint64_t t0 = plat_now_ns();
    if (noverlays > 64) noverlays = 64;
    Dir *ov[64];
    int found[64];
    uint64_t read_ns[64];
    if (noverlays) atomic_store(&g_mods_done, 0), atomic_store(&g_mods_phase, MODS_READING);
    for (int i = 0; i < noverlays; i++) {
        LOG("[romfs] mod %s: reading its files\n", overlays[i]);
        int before = atomic_load(&g_mods_done);
        uint64_t t = plat_now_ns();
        ov[i] = scan(overlays[i], "", 0);
        found[i] = atomic_load(&g_mods_done) - before, read_ns[i] = plat_now_ns() - t;
    }
    if (noverlays) {
        atomic_store(&g_mods_total, atomic_load(&g_mods_done));
        atomic_store(&g_mods_done, 0);
        atomic_store(&g_mods_phase, MODS_APPLYING);
    }
    for (int i = 0; i < noverlays; i++) {
        if (!ov[i]) continue;
        LOG("[romfs] mod %s: %d files found in %.1f s, applying them\n", overlays[i], found[i], read_ns[i] / 1e9);
        g_arcs_compared = g_arcs_merged = 0;
        uint64_t t = plat_now_ns();
        check_ahead(root, ov[i]);  // (after the mods before it: those it layers over)
        int n = merge(root, ov[i]);
        LOG("[romfs] mod %s: %d files in %.1f s (%d archive(s) checked against the game's, %d merged)\n", overlays[i],
            n, (plat_now_ns() - t) / 1e9, g_arcs_compared, g_arcs_merged);
    }
    atomic_store(&g_mods_phase, MODS_IDLE);
    uint64_t mods_ns = plat_now_ns() - t0;
    sort_tree(root);
    Lists l = {0};
    l.dirs = malloc(sizeof *l.dirs * (l.cd = 64));
    l.dirs[l.nd++] = root;
    flatten(root, &l);

    uint32_t dsize = 0, fsize = 0;
    for (int i = 0; i < l.nd; i++) l.dirs[i]->off = dsize, dsize += 0x18 + align4((uint32_t)strlen(l.dirs[i]->name));
    for (int i = 0; i < l.nf; i++) l.files[i]->off = fsize, fsize += 0x20 + align4((uint32_t)strlen(l.files[i]->name));
    uint64_t data = 0;
    for (int i = 0; i < l.nf; i++) {
        data = align16(data);
        l.files[i]->data_off = data;
        l.files[i]->rpath = rel_path(l.files[i]);
        data += l.files[i]->size;
    }
    uint32_t nbd = bucket_count((uint32_t)l.nd), nbf = bucket_count((uint32_t)l.nf);
    uint64_t dhash_off = (DATA_START + data + 3) & ~3ull;
    uint64_t dmeta_off = dhash_off + 4ull * nbd, fhash_off = dmeta_off + dsize, fmeta_off = fhash_off + 4ull * nbf;
    im->tables_off = dhash_off;
    im->tables_size = fmeta_off + fsize - dhash_off;
    im->tables = calloc(1, im->tables_size);
    uint32_t *dbuckets = (uint32_t *)im->tables, *fbuckets = (uint32_t *)(im->tables + (fhash_off - dhash_off));
    uint8_t *dtab = im->tables + (dmeta_off - dhash_off), *ftab = im->tables + (fmeta_off - dhash_off);
    for (uint32_t i = 0; i < nbd; i++) dbuckets[i] = EMPTY;
    for (uint32_t i = 0; i < nbf; i++) fbuckets[i] = EMPTY;
    for (int i = 0; i < l.nd; i++) {
        Dir *d = l.dirs[i];
        uint8_t *e = dtab + d->off;
        uint32_t parent = d->parent ? d->parent->off : 0, nl = (uint32_t)strlen(d->name);
        // flatten keeps each parent's children together: the next sibling needs no directory-wide search.
        uint32_t sib = i + 1 < l.nd && l.dirs[i + 1]->parent == d->parent ? l.dirs[i + 1]->off : EMPTY;
        uint32_t h = name_hash(parent, d->name) % nbd;
        put32(e, parent);
        put32(e + 4, sib);
        put32(e + 8, d->ndirs ? d->dirs[0]->off : EMPTY);
        put32(e + 12, d->nfiles ? d->files[0]->off : EMPTY);
        put32(e + 16, dbuckets[h]);
        put32(e + 20, nl);
        memcpy(e + 0x18, d->name, nl);
        dbuckets[h] = d->off;
    }
    for (int i = 0; i < l.nf; i++) {
        File *f = l.files[i];
        uint8_t *e = ftab + f->off;
        uint32_t nl = (uint32_t)strlen(f->name);
        uint32_t sib = i + 1 < l.nf && l.files[i + 1]->parent == f->parent ? l.files[i + 1]->off : EMPTY;
        uint32_t h = name_hash(f->parent->off, f->name) % nbf;
        put32(e, f->parent->off);
        put32(e + 4, sib);
        put64(e + 8, f->data_off);
        put64(e + 16, f->size);
        put32(e + 24, fbuckets[h]);
        put32(e + 28, nl);
        memcpy(e + 0x20, f->name, nl);
        fbuckets[h] = f->off;
    }
    uint64_t hv[10] = {0x50, dhash_off, 4ull * nbd, dmeta_off, dsize, fhash_off, 4ull * nbf, fmeta_off, fsize, DATA_START};
    memcpy(im->hdr, hv, sizeof hv);
    im->size = fmeta_off + fsize;
    im->files = l.files;  // (flatten order is data order)
    im->nfiles = l.nf;
    free(l.dirs);
    LOG("[romfs] %d files, %d folders, image %.1f GB\n", l.nf, l.nd, im->size / 1e9);
    LOG("[boot] romfs image ready in %.3f s (mods %.3f s)\n", (plat_now_ns() - started) / 1e9, mods_ns / 1e9);
    // (version 1.4.0's is 12.3 GB. A copy cut short, with every file there but some of them empty, starts and then fails in
    // ways that look like the port's: seen as a black picture and a call to nothing)
    if (im->size < 12000000000ull) LOG("[romfs] WARNING: smaller than the game's 12.3 GB: some files are probably incomplete\n");
    return true;
}

bool romfs_open(const char *base_dir, const char *const *overlays, int noverlays) {
    return build(&g_main, base_dir, overlays, noverlays, true);
}

RomfsImage *romfs_image_open(const char *dir) {
    RomfsImage *im = calloc(1, sizeof *im);
    if (!build(im, dir, NULL, 0, false)) { free(im); return NULL; }
    return im;
}

uint64_t romfs_size(void) { return g_main.size; }
uint64_t romfs_image_size(const RomfsImage *im) { return im->size; }

// ---- host file descriptors (a small cache: the image has tens of thousands of files)
#define FDC 64
static struct { File *f; int fd; uint64_t used; } fdc[FDC];
static uint64_t fdc_clock;
static pthread_mutex_t fdc_lock = PTHREAD_MUTEX_INITIALIZER;

static int64_t read_file(File *f, uint8_t *dst, uint64_t off, uint64_t n) {
    pthread_mutex_lock(&fdc_lock);
    int slot = -1, oldest = 0;
    for (int i = 0; i < FDC; i++) {
        if (fdc[i].f == f) { slot = i; break; }
        if (fdc[i].used < fdc[oldest].used) oldest = i;
    }
    if (slot < 0) {
        slot = oldest;
        if (fdc[slot].f) close(fdc[slot].fd);
        fdc[slot].f = f;
        fdc[slot].fd = open(f->path, O_RDONLY | O_BINARY);
        if (fdc[slot].fd < 0) LOG("[romfs] cannot open %s\n", f->path);
    }
    fdc[slot].used = ++fdc_clock;
    int fd = fdc[slot].fd;
    pthread_mutex_unlock(&fdc_lock);  // (pread doesn't move the file position: safe while others use it)
    if (fd < 0) return -1;
    return plat_pread(fd, dst, n, (off_t)off);  // (dst: an IPC buffer in guest memory, platform.h)
}

static int file_at(const RomfsImage *im, uint64_t rel) {  // index of the file whose padded data range holds rel, or -1
    int lo = 0, hi = im->nfiles - 1, best = -1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (im->files[mid]->data_off <= rel) { best = mid; lo = mid + 1; }
        else hi = mid - 1;
    }
    return best;
}

const char *romfs_file_at(uint64_t off) {
    if (off < DATA_START) return NULL;
    int i = file_at(&g_main, off - DATA_START);
    return i >= 0 && off - DATA_START < g_main.files[i]->data_off + g_main.files[i]->size ? g_main.files[i]->rpath : NULL;
}

const char *romfs_host_path(const char *rpath) {
    while (*rpath == '/') rpath++;
    for (int i = 0; i < g_main.nfiles; i++)  // (rare: movies)
        if (!strcasecmp(g_main.files[i]->rpath, rpath)) return g_main.files[i]->path;
    return NULL;
}

uint64_t romfs_image_read(const RomfsImage *im, uint8_t *dst, uint64_t off, uint64_t size) {
    if (off >= im->size) return 0;
    if (off + size > im->size) size = im->size - off;
    uint64_t done = 0;
    while (done < size) {
        uint64_t o = off + done, n = size - done;
        if (o < DATA_START) {  // header
            if (n > DATA_START - o) n = DATA_START - o;
            memcpy(dst + done, im->hdr + o, n);
        } else if (o >= im->tables_off) {  // tables
            memcpy(dst + done, im->tables + (o - im->tables_off), n);
        } else {  // file data (and the padding between files)
            if (o + n > im->tables_off) n = im->tables_off - o;
            uint64_t rel = o - DATA_START;
            int i = file_at(im, rel);
            File *f = i >= 0 ? im->files[i] : NULL;
            if (f && rel < f->data_off + f->size) {
                uint64_t in = rel - f->data_off, avail = f->size - in;
                if (n > avail) n = avail;
                int64_t r = read_file(f, dst + done, in, n);
                if (r < 0) r = 0;
                if ((uint64_t)r < n) memset(dst + done + r, 0, n - r);
            } else {  // padding up to the next file
                uint64_t next = i + 1 < im->nfiles ? im->files[i + 1]->data_off : im->tables_off - DATA_START;
                if (n > next - rel) n = next - rel;
                memset(dst + done, 0, n);
            }
        }
        done += n;
    }
    return done;
}

uint64_t romfs_read(uint8_t *dst, uint64_t off, uint64_t size) { return romfs_image_read(&g_main, dst, off, size); }
