// Timed log lines. LOG() in runtime/rt.h calls this: every line starts with [  <seconds>] (since the port started), and a
// line continued by a call without a trailing newline keeps its first stamp. Upstream writes such stamps from
// runtime/log.c as well; the format matches it ([ 1234.567], seconds with milliseconds).
//
// The stamp is skipped while the line's first bytes are already in (a continuation), and the lock is a spin with a
// bound: a log call must never be able to wedge a guest thread.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "rt.h"

#define STAMP_LEN 13

static uint64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static uint64_t start_ns;
static int bol = 1;  // (at the start of a line)

void rt_logf(const char *fmt, ...) {
    static char buf[8192];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    static int busy;
    bool locked = false;
    for (int i = 0; i < 2000; i++) {
        if (!__atomic_exchange_n(&busy, 1, __ATOMIC_ACQUIRE)) { locked = true; break; }  // we own it
    }                                                 // (a moment; past that, log anyway rather than wait)
    if (!start_ns) start_ns = now_ns();
    if (bol && n > 0) {
        char stamp[STAMP_LEN + 4];
        double s = (double)(now_ns() - start_ns) / 1e9;
        int m = snprintf(stamp, sizeof stamp, "[%10.3f] ", s);
        fwrite(stamp, 1, (size_t)m, stderr);
    }
    if (n >= (int)sizeof buf) {  // (longer than the buffer: the rest straight through; assume it ended with a newline)
        fputs(buf, stderr);
        bol = 1;
    } else {
        fwrite(buf, 1, (size_t)n, stderr);
        if (n) bol = buf[n - 1] == '\n';
    }
    if (locked) __atomic_store_n(&busy, 0, __ATOMIC_RELEASE);
}
