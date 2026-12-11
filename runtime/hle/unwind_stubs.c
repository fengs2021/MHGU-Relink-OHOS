// The three weak data symbols a GCC-built game library leaves undefined.
//
// libmhgugame.so (built with the OHOS clang, -fexceptions) carries weak references to the classic Itanium-ABI
// frame registration helpers and to __at_fini. A weak undefined reference binds to 0, and the calls the library
// makes through them then land on guest address 0: the runtime reports them as "NULL call ... treated as an
// unimplemented import (returns 0)" (runtime/dispatch.c) - about one per frame here.
//
// Providing them as real, callable no-ops is enough: the unwind tables only matter while an exception is being
// thrown, and the game does not throw across these paths; what matters is that the call has somewhere to go.
// (visibility default: the runtime is compiled with -fvisibility=hidden and linked with --export-dynamic.)
#include <stddef.h>

__attribute__((visibility("default"))) void __register_frame_info(const void *begin, void *ob) {
    (void)begin, (void)ob;
}

__attribute__((visibility("default"))) void *__deregister_frame_info(const void *begin) {
    (void)begin;
    return NULL;
}

__attribute__((visibility("default"))) void __register_frame_info_bases(const void *begin, void *ob, void *tbase, void *dbase) {
    (void)begin, (void)ob, (void)tbase, (void)dbase;
}

__attribute__((visibility("default"))) void *__deregister_frame_info_bases(const void *begin) {
    (void)begin;
    return NULL;
}

__attribute__((visibility("default"))) void __at_fini(void) {
}
