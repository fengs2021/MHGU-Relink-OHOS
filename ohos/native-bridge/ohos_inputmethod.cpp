// Official InputMethod C API (API 12+) bridge for the game's software keyboard.
// Replaces the old "200ms ArkTS poll + TextInput overlay" workaround: the native
// engine now attaches to the system IME directly and gets text through callbacks.
#include <inputmethod/inputmethod_controller_capi.h>
#include <inputmethod/inputmethod_text_editor_proxy_capi.h>
#include <inputmethod/inputmethod_attach_options_capi.h>
#include <inputmethod/inputmethod_inputmethod_proxy_capi.h>
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>

// core_textInput forwards to SDL (declared in core_entry.cpp):
// action 0 = text, 1 = RETURN, 2 = BACKSPACE, 3 = ESC
extern "C" int core_textInput(const char *text, int action);

static InputMethod_TextEditorProxy *g_proxy = NULL;
static InputMethod_InputMethodProxy *g_im = NULL;
static InputMethod_AttachOptions *g_opts = NULL;
static bool g_attached = false;

// UTF-16 -> UTF-8 (char16_t is 2 bytes; game text is ASCII names mostly, but do it right).
static void utf16_to_utf8(const char16_t *src, size_t len, char *dst, size_t dstsz) {
    size_t o = 0;
    for (size_t i = 0; i < len && o + 4 < dstsz; i++) {
        unsigned int c = (unsigned int) src[i];
        if (c >= 0xD800 && c <= 0xDBFF && i + 1 < len) {
            unsigned int lo = (unsigned int) src[i + 1];
            if (lo >= 0xDC00 && lo <= 0xDFFF) {
                c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00); i++;
            }
        }
        if (c < 0x80) dst[o++] = (char) c;
        else if (c < 0x800) { dst[o++] = (char)(0xC0 | (c >> 6)); dst[o++] = (char)(0x80 | (c & 0x3F)); }
        else if (c < 0x10000) { dst[o++] = (char)(0xE0 | (c >> 12)); dst[o++] = (char)(0x80 | ((c >> 6) & 0x3F)); dst[o++] = (char)(0x80 | (c & 0x3F)); }
        else { dst[o++] = (char)(0xF0 | (c >> 18)); dst[o++] = (char)(0x80 | ((c >> 12) & 0x3F)); dst[o++] = (char)(0x80 | ((c >> 6) & 0x3F)); dst[o++] = (char)(0x80 | (c & 0x3F)); }
    }
    dst[o] = 0;
}

static void cb_insert(InputMethod_TextEditorProxy *p, const char16_t *text, size_t len) {
    (void) p;
    static char buf[1024];
    utf16_to_utf8(text, len, buf, sizeof buf);
    fprintf(stderr, "[ime] insert: %s\n", buf);
    core_textInput(buf, 0);  // SDL_EVENT_TEXT_INPUT
}
static void cb_delete_backward(InputMethod_TextEditorProxy *p, int32_t len) {
    (void) p; (void) len;
    core_textInput("", 2);  // SDL BACKSPACE
}
static void cb_delete_forward(InputMethod_TextEditorProxy *p, int32_t len) {
    (void) p; (void) len;
    core_textInput("", 2);
}
static void cb_enter(InputMethod_TextEditorProxy *p, InputMethod_EnterKeyType type) {
    (void) p; (void) type;
    core_textInput("", 1);  // SDL RETURN (confirms the name)
}

extern "C" int core_imeStart(void) {
    if (g_attached) return 0;
    g_proxy = OH_TextEditorProxy_Create();
    if (!g_proxy) return -1;
    OH_TextEditorProxy_SetInsertTextFunc(g_proxy, cb_insert);
    OH_TextEditorProxy_SetDeleteBackwardFunc(g_proxy, cb_delete_backward);
    OH_TextEditorProxy_SetDeleteForwardFunc(g_proxy, cb_delete_forward);
    OH_TextEditorProxy_SetSendEnterKeyFunc(g_proxy, cb_enter);
    g_opts = OH_AttachOptions_Create(true);  // show keyboard
    if (!g_opts) { OH_TextEditorProxy_Destroy(g_proxy); g_proxy = NULL; return -2; }
    InputMethod_ErrorCode e = OH_InputMethodController_Attach(g_proxy, g_opts, &g_im);
    if (e != IME_ERR_OK) {
        fprintf(stderr, "[ime] attach failed: %d\n", (int)e);
        OH_AttachOptions_Destroy(g_opts); g_opts = NULL;
        OH_TextEditorProxy_Destroy(g_proxy); g_proxy = NULL;
        return -3;
    }
    g_attached = true;
    fprintf(stderr, "[ime] attached, system keyboard shown\n");
    return 0;
}

extern "C" int core_imeStop(void) {
    if (!g_attached) return 0;
    if (g_im) OH_InputMethodController_Detach(g_im);
    g_im = NULL;
    if (g_opts) { OH_AttachOptions_Destroy(g_opts); g_opts = NULL; }
    if (g_proxy) { OH_TextEditorProxy_Destroy(g_proxy); g_proxy = NULL; }
    g_attached = false;
    fprintf(stderr, "[ime] detached\n");
    return 0;
}
