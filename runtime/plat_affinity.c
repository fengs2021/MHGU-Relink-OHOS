// CPU-cluster affinity for the port's threads (2026-12-12, power/perf work).
// Reads the phone's CPU topology once (online CPUs + each CPU's max frequency), groups the CPUs into
// frequency tiers (little/mid/big), and lets every thread pick a tier. The game's own thread metadata
// (its ideal core + priority, Switch semantics) drives the mapping:
//   guest core 3        -> big   (the game's main tick + render submit)
//   guest core 2 or 1   -> mid   (workers)
//   guest core 0        -> little (background)
//   guest prio < 28     -> at least mid (audio and other high-priority guests never land on little)
// The vsync pacer lands on little (it only wakes once a frame), the BCn texture decoders on mid.
// Tiers come from the CPUs' own max frequencies (cpuinfo_max_freq): the highest tier is big, the lowest
// is little, everything between is mid. When cpufreq is unreadable the clusters are taken from each CPU's
// core_cpus_list instead (same list = same DynamIQ cluster).
// MHGU_NOAFFINITY=1 disables everything; a probe that finds no tiers leaves every call a no-op and the
// kernel scheduler owns the placement as before.
#define _GNU_SOURCE
#include <errno.h>
#include <pthread.h>
#include <qos/qos.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "platform.h"

// The system re-balances app threads on its own (it moves them back out of the big cores), so the
// placement has to be re-asserted: a monitor thread walks the table every 250 ms and puts any
// thread that drifted back onto its cluster.
#define AFF_MAX_THREADS 256
struct aff_slot { pthread_t tid; int cls; int alive; };
static struct aff_slot g_slots[AFF_MAX_THREADS];
static int g_nslots;
static pthread_mutex_t g_slot_lock = PTHREAD_MUTEX_INITIALIZER;
// The system's own QoS (libqos, API 12+): a thread's QoS decides which cgroup it runs in, i.e. whether
// the scheduler may place it on the big cores. It is the supported way to ask for the big cluster (asking
// through the affinity mask alone fails with EINVAL: the app's cpuset covers only a few cores).
// Levels: 0 background, 1 utility, 2 default, 3 user-initiated, 4 deadline-request, 5 user-interactive.
void plat_qos_set(int level) {
    int rc = OH_QoS_SetThreadQoS((QoS_Level)level);
    static int reported;
    if (rc != 0 && !reported) { reported = 1; fprintf(stderr, "[qos] SetThreadQoS(%d) failed: %d\n", level, rc); }
}

static int g_ready;                  // topology probed and usable
static cpu_set_t g_set[3];           // [0] little, [1] mid, [2] big
static int g_ncpu;

static int cpu_max_freq_khz(int c) {
    char p[96];
    snprintf(p, sizeof p, "/sys/devices/system/cpu/cpu%d/cpufreq/cpuinfo_max_freq", c);
    FILE *f = fopen(p, "r");
    if (!f) return -1;
    int khz = -1;
    if (fscanf(f, "%d", &khz) != 1) khz = -1;
    fclose(f);
    return khz;
}

// the number of online cpus, from /sys/devices/system/cpu/online ("0-3", "0,4,6-7")
static int online_cpus(void) {
    FILE *f = fopen("/sys/devices/system/cpu/online", "r");
    if (!f) return -1;
    char onl[256] = "";
    if (!fgets(onl, sizeof onl, f)) { fclose(f); return -1; }
    fclose(f);
    int hi = -1;
    const char *p = onl;
    while (*p) {
        if (*p >= '0' && *p <= '9') {
            int v = (int)strtol(p, (char **)&p, 10);
            if (v > hi) hi = v;
            if (*p == '-') { p++; v = (int)strtol(p, (char **)&p, 10); if (v > hi) hi = v; }
        } else p++;
    }
    return hi + 1;
}

static void *aff_monitor(void *arg);

void plat_affinity_init(void) {
    if (getenv("MHGU_NOAFFINITY")) return;
    g_ncpu = online_cpus();
    if (g_ncpu < 2 || g_ncpu > 256) return;

    int freq[256] = {0};
    int order[256], on = 0;
    for (int c = 0; c < g_ncpu; c++) {
        freq[c] = cpu_max_freq_khz(c);
        if (freq[c] > 0) order[on++] = c;
    }

    // frequency tiers: consecutive cpus (sorted desc) whose max freq is within 5% of each other
    int tier_of[256], ntier = 0;
    int tier_lo[32], tier_hi[32];
    if (on >= 2) {
        for (int i = 0; i < on - 1; i++)
            for (int j = i + 1; j < on; j++)
                if (freq[order[j]] > freq[order[i]]) { int t = order[i]; order[i] = order[j]; order[j] = t; }
        int cur = -1, base = 0;
        for (int i = 0; i < on; i++) {
            int c = order[i];
            if (cur < 0 || freq[c] * 20 < base * 19) {   // a new tier (more than 5% below the tier's first cpu)
                if (cur >= 0) tier_hi[cur] = i - 1;
                cur = ntier++;
                tier_lo[cur] = i;
                base = freq[c];
            }
            tier_of[c] = cur;
        }
        if (cur >= 0) tier_hi[cur] = on - 1;
    }

    if (ntier >= 2) {
        CPU_ZERO(&g_set[0]); CPU_ZERO(&g_set[1]); CPU_ZERO(&g_set[2]);
        for (int i = 0; i < on; i++) {
            int c = order[i], t = tier_of[c];
            int cls = (t == 0) ? 2 : (t == ntier - 1) ? 0 : 1;   // highest tier = big, lowest = little
            if (ntier == 2 && t == ntier - 1) cls = 0;            // two tiers: the low one is both little and mid
            CPU_SET(c, &g_set[cls]);
        }
        // with two tiers the mid set stays empty: the mid guests then share the little cores
        if (CPU_COUNT(&g_set[1]) == 0) {
            for (int i = 0; i < on; i++) if (CPU_ISSET(order[i], &g_set[0])) CPU_SET(order[i], &g_set[1]);
        }
        g_ready = 1;
        fprintf(stderr, "[affinity] %d cpus, %d tiers:", on, ntier);
        for (int t = 0; t < ntier; t++) {
            fprintf(stderr, " t%d=[", t);
            for (int i = tier_lo[t]; i <= tier_hi[t]; i++) fprintf(stderr, "%d%s", order[i], i < tier_hi[t] ? "," : "");
            fprintf(stderr, "]");
        }
        fprintf(stderr, " little=%d mid=%d big=%d\n", CPU_COUNT(&g_set[0]), CPU_COUNT(&g_set[1]), CPU_COUNT(&g_set[2]));
        return;
    }

    // Fallback: cpufreq is often blocked inside an app sandbox. Cluster by core_cpus_list
    // (the same list = the same DynamIQ cluster), ordered by the lowest cpu number in each cluster
    // (little cores are enumerated first on the usual ARM SoCs).
    {
        int seen[256] = {0}, ncl = 0;
        int cl[32][256], cln[32] = {0}, cllo[32] = {0};
        char path[96], list[96];
        for (int c = 0; c < g_ncpu && ncl < 32; c++) {
            if (seen[c]) continue;
            snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%d/topology/core_cpus_list", c);
            FILE *f2 = fopen(path, "r");
            if (!f2) continue;
            if (!fgets(list, sizeof list, f2)) { fclose(f2); continue; }
            fclose(f2);
            char *p2 = list;
            while (*p2) {
                if (*p2 >= '0' && *p2 <= '9') {
                    int v = (int)strtol(p2, &p2, 10);
                    if (v < g_ncpu && !seen[v]) { seen[v] = 1; cl[ncl][cln[ncl]++] = v; }
                    if (*p2 != ',') break; else p2++;
                } else p2++;
            }
            if (!cln[ncl]) continue;
            int lo = 1 << 30;
            for (int k = 0; k < cln[ncl]; k++) if (cl[ncl][k] < lo) lo = cl[ncl][k];
            cllo[ncl] = lo; ncl++;
        }
        if (ncl < 2) return;
        for (int i = 0; i < ncl - 1; i++)
            for (int j = i + 1; j < ncl; j++)
                if (cllo[j] < cllo[i]) {
                    int tmp[256], tn = cln[j]; memcpy(tmp, cl[j], sizeof(int) * tn);
                    cln[j] = cln[i]; memcpy(cl[j], cl[i], sizeof(int) * cln[i]);
                    cln[i] = tn; memcpy(cl[i], tmp, sizeof(int) * tn);
                    int tl = cllo[i]; cllo[i] = cllo[j]; cllo[j] = tl;
                }
        CPU_ZERO(&g_set[0]); CPU_ZERO(&g_set[1]); CPU_ZERO(&g_set[2]);
        for (int k = 0; k < cln[0]; k++) CPU_SET(cl[0][k], &g_set[0]);
        for (int k = 0; k < cln[ncl - 1]; k++) CPU_SET(cl[ncl - 1][k], &g_set[2]);
        for (int ci = 1; ci < ncl - 1; ci++)
            for (int k = 0; k < cln[ci]; k++) CPU_SET(cl[ci][k], &g_set[1]);
        g_ready = 1;
        fprintf(stderr, "[affinity] fallback: %d clusters, little=%d mid=%d big=%d\n", ncl,
                CPU_COUNT(&g_set[0]), CPU_COUNT(&g_set[1]), CPU_COUNT(&g_set[2]));
    }

    pthread_t mon;
    if (pthread_create(&mon, NULL, aff_monitor, NULL) == 0) pthread_detach(mon);
}

void plat_affinity_apply_current(int cls) {
    if (!g_ready || cls < 0 || cls > 2) return;
    const cpu_set_t *want = &g_set[cls];
    if (CPU_COUNT(want) == 0) return;
    cpu_set_t cur;
    CPU_ZERO(&cur);
    if (sched_getaffinity(0, sizeof cur, &cur) != 0) return;
    // only the cpus the thread may actually use (the app's cpuset): asking for a core outside it fails
    cpu_set_t set;
    CPU_ZERO(&set);
    for (int c = 0; c < g_ncpu; c++) if (CPU_ISSET(c, want) && CPU_ISSET(c, &cur)) CPU_SET(c, &set);
    if (CPU_COUNT(&set) == 0) return;
    if (CPU_EQUAL(&cur, &set)) return;
    if (sched_setaffinity(0, sizeof set, &set) != 0) {
        static int reported;
        if (!reported) { reported = 1; fprintf(stderr, "[affinity] sched_setaffinity(cls %d) failed: %s\n", cls, strerror(errno)); }
    }
}

// Put the calling thread back on every online cpu: the app's own runtime may have parked the whole
// process on the little cores, and a child thread inherits that mask (so the guest threads would all
// stay on the little cluster whatever we ask for).
void plat_affinity_set_full(void) {
    if (!g_ready) return;
    cpu_set_t all;
    CPU_ZERO(&all);
    for (int c = 0; c < g_ncpu; c++) CPU_SET(c, &all);
    cpu_set_t cur;
    CPU_ZERO(&cur);
    if (sched_getaffinity(0, sizeof cur, &cur) == 0 && CPU_EQUAL(&cur, &all)) return;
    if (sched_setaffinity(0, sizeof all, &all) != 0) {
        fprintf(stderr, "[affinity] sched_setaffinity(all) failed: %s\n", strerror(errno));
    } else {
        fprintf(stderr, "[affinity] core thread released to all %d cpus\n", g_ncpu);
    }
}

void plat_affinity_guest(int core, int prio) {
    if (!g_ready) return;
    // core 0 is the Switch default ("no preference"), not "background": sending those threads to the
    // little cluster starves the game (the main tick ran on the little cores and the frame rate
    // dropped to 30). Only the main tick (core 3) is given a fixed placement, on the fastest cpus the
    // app may use; every other guest thread keeps the placement the system gave it (moving them around
    // only costs frames). The idle-ish helpers (the vsync pacer, the texture decoders) are placed by
    // their own code.
    // Placement by what the game asked for: the main tick (core 3) and the threads with a priority
    // at or below the main thread's (44) do the real work, so they go to the fast cores; the rest are
    // background (they sleep on events) and may stay on the little cores, which then keep their clocks
    // low and cost much less.
    int cls;
    if (core >= 3) cls = 2;
    else if (prio >= 0 && prio <= 44) cls = 2;
    else cls = 0;
    plat_affinity_apply_current(cls);
    pthread_mutex_lock(&g_slot_lock);
    if (g_nslots < AFF_MAX_THREADS) {
        g_slots[g_nslots].tid = pthread_self();
        g_slots[g_nslots].cls = cls;
        g_slots[g_nslots].alive = 1;
        g_nslots++;
    }
    pthread_mutex_unlock(&g_slot_lock);
}

// put one thread back on its cluster (the mask it drifted to is read from the kernel)
static void aff_place(pthread_t tid, int cls) {
    const cpu_set_t *want = &g_set[cls];
    if (CPU_COUNT(want) == 0) return;
    cpu_set_t cur;
    CPU_ZERO(&cur);
    if (pthread_getaffinity_np(tid, sizeof cur, &cur) != 0) return;
    cpu_set_t set;
    CPU_ZERO(&set);
    for (int c = 0; c < g_ncpu; c++) if (CPU_ISSET(c, want) && CPU_ISSET(c, &cur)) CPU_SET(c, &set);
    if (CPU_COUNT(&set) == 0 || CPU_EQUAL(&cur, &set)) return;
    pthread_setaffinity_np(tid, sizeof set, &set);
}

static void *aff_monitor(void *arg) {
    (void)arg;
    for (;;) {
        plat_sleep_until_ns(plat_now_ns() + 250000000ull);
        pthread_mutex_lock(&g_slot_lock);
        for (int i = 0; i < g_nslots; i++) {
            if (!g_slots[i].alive) continue;
            aff_place(g_slots[i].tid, g_slots[i].cls);
        }
        pthread_mutex_unlock(&g_slot_lock);
    }
    return NULL;
}
