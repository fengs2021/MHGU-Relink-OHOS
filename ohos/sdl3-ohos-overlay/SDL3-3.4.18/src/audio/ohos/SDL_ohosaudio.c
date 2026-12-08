/*
  Simple DirectMedia Layer
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely, subject to the following conditions:

  1. The origin of this software must not be misrepresented; you must not
     claim that you wrote the original software. If you use this software
     in a product, an acknowledgment in the original product's copyright
     notice would be appreciated but is not required.
  2. Altered source versions must be plainly marked as such, and must not be
     misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
*/
#include "SDL_internal.h"

#ifdef SDL_AUDIO_DRIVER_OHOS

/* HarmonyOS (OHOS) audio output driver using OHAudio's C API.
   Callback-driven push model: the OHAudio renderer's write-data callback
   runs on the system audio thread and pulls PCM from a ring buffer; SDL's
   playback thread fills it via GetDeviceBuf/PlayDevice.
   Fixed format: 48000 Hz, stereo, F32LE.

   Layout (the earlier ring-of-bytes version glitched):
     - staging: SDL's own buffer, always contiguous and always safe to write
       (GetDeviceBuf hands it out; SDL writes exactly buffer_size bytes there).
     - ring:    a byte ring of OHOS_RING_SLOTS slots. PlayDevice copies the
       staging buffer in (wrap-safe), the callback copies the audio out
       (wrap-safe). One mutex guards the ring.
     - credits: a semaphore counting how far the producer may run ahead of the
       consumer. The callback returns one credit per buffer it consumed; the
       producer waits for a credit before filling again (WaitDevice). That is
       the back pressure: the producer stays ~OHOS_RING_SLOTS-2 buffers ahead,
       which is what absorbs the guest's hiccups without audible silence. */

#include "../SDL_sysaudio.h"

#include <ohaudio/native_audiostreambuilder.h>
#include <ohaudio/native_audiorenderer.h>
#include <ohaudio/native_audiostream_base.h>
#include <ohaudio/native_audio_resource_manager.h>
#include <time.h>

struct SDL_PrivateAudioData
{
    OH_AudioStreamBuilder *builder;
    OH_AudioRenderer *renderer;
    SDL_Mutex *lock;          /* guards the ring */
    Uint8 *staging;           /* SDL writes here (always contiguous) */
    size_t staging_bytes;     /* == device->buffer_size */
    Uint8 *ring;              /* ring_bytes: OHOS_RING_SLOTS slots */
    size_t ring_bytes;
    size_t written;           /* bytes handed to the ring by the producer */
    size_t read;              /* bytes taken out by the callback */
    size_t credited;          /* bytes already given back as credits */
    SDL_Semaphore *semaphore; /* credits: the producer's headroom */
    OH_AudioResourceManager *resmgr;  /* official audio workgroup (API 20+) */
    OH_AudioWorkgroup *workgroup;
    int32_t wg_token;
    Uint64 underflows;        /* times the callback had nothing to play */
    Uint64 overruns;          /* times the producer lapped the consumer */
};

/* Frame size is pinned to SDL's buffer_size (SetFrameSizeInCallback), so the
   semaphore credits align exactly and the old period-mismatch drift is gone.
   8 slots (~165 ms) absorbs scheduling jitter; underflows play silence via
   RESULT_INVALID. 16/48-slot rings were tried and only added delay. */
#define OHOS_RING_SLOTS 8
#define OHOS_CREDITS (OHOS_RING_SLOTS - 2)
#define OHOS_SAMPLE_RATE 48000
#define OHOS_CHANNELS 2

/* Called on the OHAudio system audio thread. Pull PCM from the ring. */
static OH_AudioData_Callback_Result SDLCALL OHOS_WriteDataCallback(OH_AudioRenderer *renderer, void *userdata, void *audioData, int32_t audioDataSize)
{
    SDL_AudioDevice *device = (SDL_AudioDevice *) userdata;
    struct SDL_PrivateAudioData *hidden = device->hidden;
    (void) renderer;

    Uint8 *output = (Uint8 *) audioData;
    const size_t need = (size_t) audioDataSize;
    size_t done = 0;
    size_t credits = 0;
    /* Join the official workgroup once (first callback runs on the audio thread),
       then mark this frame's work window so the system schedules it on time. */
    if (hidden->workgroup && !hidden->wg_token) {
        OH_AudioWorkgroup_AddCurrentThread(hidden->workgroup, &hidden->wg_token);
    }
    uint64_t wg_start = 0, wg_deadline = 0;
    if (hidden->workgroup && hidden->wg_token) {
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        wg_start = (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
        /* The callback must finish before the next period: need bytes / (48000*2ch*4B) seconds. */
        wg_deadline = wg_start + (need * 1000) / (OHOS_SAMPLE_RATE * OHOS_CHANNELS * 4);
        if (wg_deadline <= wg_start) wg_deadline = wg_start + 10;
        OH_AudioWorkgroup_Start(hidden->workgroup, wg_start, wg_deadline);
    }

    SDL_LockMutex(hidden->lock);
    /* written is never below read (the producer only ever moves it forward),
       so this subtraction cannot wrap around. */
    const size_t avail = hidden->written - hidden->read;
    /* Huawei's own guidance: when a full period cannot be supplied, do NOT hand the
       system a partly-filled buffer of silence + RESULT_VALID (that is played and
       heard as crackling). Return RESULT_INVALID instead: the system discards this
       period and asks again, with no audible glitch. So only consume a whole period
       here; partial data stays in the ring for the next callback. */
    if (avail < need) {
        hidden->underflows++;
        if ((hidden->underflows & 127) == 1) {
            SDL_LogWarn(SDL_LOG_CATEGORY_AUDIO,
                        "OHOS audio: underflow #%llu (need %u, queued %u) -> INVALID",
                        (unsigned long long) hidden->underflows, (unsigned) need, (unsigned) avail);
        }
        SDL_UnlockMutex(hidden->lock);
        if (hidden->workgroup && hidden->wg_token) OH_AudioWorkgroup_Stop(hidden->workgroup);
        return AUDIO_DATA_CALLBACK_RESULT_INVALID;
    }
    {
        const size_t pos = hidden->read % hidden->ring_bytes;
        const size_t first = SDL_min(need, hidden->ring_bytes - pos);
        SDL_memcpy(output, &hidden->ring[pos], first);
        if (need > first) {
            SDL_memcpy(&output[first], &hidden->ring[0], need - first);
        }
        hidden->read += need;
        done = need;
        /* One credit back per whole buffer the consumer has taken. */
        if (hidden->read - hidden->credited >= hidden->staging_bytes) {
            credits = (hidden->read - hidden->credited) / hidden->staging_bytes;
            hidden->credited += credits * hidden->staging_bytes;
        }
    }
    SDL_UnlockMutex(hidden->lock);

    for (size_t i = 0; i < credits; i++) {
        SDL_SignalSemaphore(hidden->semaphore);
    }
    (void) device;
    if (hidden->workgroup && hidden->wg_token) OH_AudioWorkgroup_Stop(hidden->workgroup);
    return AUDIO_DATA_CALLBACK_RESULT_VALID;
}

/* Drop everything queued in the ring: called when the app resumes from pause or a
   loading transition, so stale audio (which would play before anything new and
   desync the game) is discarded instead. Mirrors AudioRenderer.flush() guidance. */
static struct SDL_PrivateAudioData *g_ohos_hidden = NULL;

void SDL_OHOS_FlushRing(void)
{
    if (!g_ohos_hidden) return;
    SDL_LockMutex(g_ohos_hidden->lock);
    g_ohos_hidden->written = 0;
    g_ohos_hidden->read = 0;
    g_ohos_hidden->credited = 0;
    SDL_UnlockMutex(g_ohos_hidden->lock);
}

static Uint8 *OHOS_GetDeviceBuf(SDL_AudioDevice *device, int *buffer_size)
{
    struct SDL_PrivateAudioData *hidden = device->hidden;
    *buffer_size = device->buffer_size;
    /* The staging buffer: one allocation, always contiguous, never overwritten
       by the callback while SDL is filling it. */
    return hidden->staging;
}

static bool OHOS_WaitDevice(SDL_AudioDevice *device)
{
    while (!SDL_GetAtomicInt(&device->shutdown)) {
        if (SDL_WaitSemaphoreTimeout(device->hidden->semaphore, 100)) {
            return true;
        }
    }
    return true;
}

static bool OHOS_PlayDevice(SDL_AudioDevice *device, const Uint8 *buffer, int buflen)
{
    struct SDL_PrivateAudioData *hidden = device->hidden;
    (void) buffer;
    SDL_LockMutex(hidden->lock);
    if ((size_t) buflen > hidden->ring_bytes - (hidden->written - hidden->read)) {
        /* The producer lapped the consumer (should not happen with the credit
           scheme): drop the oldest audio instead of overwriting what is still
           to be played. */
        hidden->read = hidden->written + (size_t) buflen - hidden->ring_bytes;
        hidden->overruns++;
    }
    {
        const size_t pos = hidden->written % hidden->ring_bytes;
        const size_t first = SDL_min((size_t) buflen, hidden->ring_bytes - pos);
        SDL_memcpy(&hidden->ring[pos], hidden->staging, first);
        if ((size_t) buflen > first) {
            SDL_memcpy(&hidden->ring[0], &hidden->staging[first], (size_t) buflen - first);
        }
    }
    hidden->written += (size_t) buflen;
    SDL_UnlockMutex(hidden->lock);
    return true;
}

static void OHOS_CloseDevice(SDL_AudioDevice *device)
{
    struct SDL_PrivateAudioData *hidden = device->hidden;
    if (hidden) {
        if (hidden->renderer) {
            OH_AudioRenderer_Stop(hidden->renderer);
            OH_AudioRenderer_Release(hidden->renderer);
            hidden->renderer = NULL;
        }
        if (hidden->builder) {
            OH_AudioStreamBuilder_Destroy(hidden->builder);
            hidden->builder = NULL;
        }
        if (hidden->semaphore) {
            SDL_DestroySemaphore(hidden->semaphore);
            hidden->semaphore = NULL;
        }
        if (hidden->workgroup && hidden->resmgr) {
            OH_AudioWorkgroup_RemoveThread(hidden->workgroup, hidden->wg_token);
            OH_AudioResourceManager_ReleaseWorkgroup(hidden->resmgr, hidden->workgroup);
            hidden->workgroup = NULL;
        }
        if (hidden->lock) {
            SDL_DestroyMutex(hidden->lock);
            hidden->lock = NULL;
        }
        SDL_free(hidden->staging);
        SDL_free(hidden->ring);
        SDL_free(hidden);
        g_ohos_hidden = NULL;
        device->hidden = NULL;
    }
}

static bool OHOS_OpenDevice(SDL_AudioDevice *device)
{
    if (device->recording) {
        return SDL_SetError("OHOS audio driver does not support recording");
    }

    struct SDL_PrivateAudioData *hidden = (struct SDL_PrivateAudioData *) SDL_calloc(1, sizeof(*hidden));
    if (!hidden) {
        return false;
    }
    device->hidden = hidden;
    g_ohos_hidden = hidden;

    /* Force the device format to what OHAudio accepts natively. */
    device->spec.format = SDL_AUDIO_F32;
    device->spec.freq = OHOS_SAMPLE_RATE;
    device->spec.channels = OHOS_CHANNELS;
    device->sample_frames = SDL_GetDefaultSampleFramesFromFreq(OHOS_SAMPLE_RATE);
    SDL_UpdatedAudioDeviceFormat(device);

    OH_AudioStream_Result res = OH_AudioStreamBuilder_Create(&hidden->builder, AUDIOSTREAM_TYPE_RENDERER);
    if (res != AUDIOSTREAM_SUCCESS) {
        return SDL_SetError("OH_AudioStreamBuilder_Create failed: %d", (int) res);
    }
    res = OH_AudioStreamBuilder_SetSamplingRate(hidden->builder, OHOS_SAMPLE_RATE);
    if (res != AUDIOSTREAM_SUCCESS) { return SDL_SetError("OHOS SetSamplingRate failed: %d", (int) res); }
    res = OH_AudioStreamBuilder_SetChannelCount(hidden->builder, OHOS_CHANNELS);
    if (res != AUDIOSTREAM_SUCCESS) { return SDL_SetError("OHOS SetChannelCount failed: %d", (int) res); }
    res = OH_AudioStreamBuilder_SetSampleFormat(hidden->builder, AUDIOSTREAM_SAMPLE_F32LE);
    if (res != AUDIOSTREAM_SUCCESS) { return SDL_SetError("OHOS SetSampleFormat failed: %d", (int) res); }
    res = OH_AudioStreamBuilder_SetEncodingType(hidden->builder, AUDIOSTREAM_ENCODING_TYPE_RAW);
    if (res != AUDIOSTREAM_SUCCESS) { return SDL_SetError("OHOS SetEncodingType failed: %d", (int) res); }
    res = OH_AudioStreamBuilder_SetLatencyMode(hidden->builder, AUDIOSTREAM_LATENCY_MODE_NORMAL);
    if (res != AUDIOSTREAM_SUCCESS) { return SDL_SetError("OHOS SetLatencyMode failed: %d", (int) res); }
    res = OH_AudioStreamBuilder_SetRendererInfo(hidden->builder, AUDIOSTREAM_USAGE_GAME);
    if (res != AUDIOSTREAM_SUCCESS) { return SDL_SetError("OHOS SetRendererInfo failed: %d", (int) res); }
    res = OH_AudioStreamBuilder_SetRendererWriteDataCallback(hidden->builder, OHOS_WriteDataCallback, device);
    if (res != AUDIOSTREAM_SUCCESS) { return SDL_SetError("OHOS SetRendererWriteDataCallback failed: %d", (int) res); }
    /* Pin the callback to exactly SDL's buffer size (what AAudio's
       setFramesPerDataCallback does on Android): the semaphore credits are counted
       in whole buffer_size blocks, and an unaligned OHAudio period would drift them
       until the ring runs dry — heard as periodic crackling. */
    res = OH_AudioStreamBuilder_SetFrameSizeInCallback(hidden->builder, (int32_t) device->sample_frames);
    if (res != AUDIOSTREAM_SUCCESS) { return SDL_SetError("OHOS SetFrameSizeInCallback failed: %d", (int) res); }
    res = OH_AudioStreamBuilder_GenerateRenderer(hidden->builder, &hidden->renderer);
    if (res != AUDIOSTREAM_SUCCESS) { return SDL_SetError("OHOS GenerateRenderer failed: %d", (int) res); }

    hidden->lock = SDL_CreateMutex();
    if (!hidden->lock) {
        return false;
    }
    hidden->staging_bytes = (size_t) device->buffer_size;
    hidden->staging = (Uint8 *) SDL_aligned_alloc(SDL_GetSIMDAlignment(), hidden->staging_bytes);
    if (!hidden->staging) {
        return false;
    }
    SDL_memset(hidden->staging, device->silence_value, hidden->staging_bytes);

    hidden->ring_bytes = (size_t) OHOS_RING_SLOTS * hidden->staging_bytes;
    hidden->ring = (Uint8 *) SDL_aligned_alloc(SDL_GetSIMDAlignment(), hidden->ring_bytes);
    if (!hidden->ring) {
        return false;
    }
    SDL_memset(hidden->ring, device->silence_value, hidden->ring_bytes);

    hidden->semaphore = SDL_CreateSemaphore(OHOS_CREDITS);
    if (!hidden->semaphore) {
        return false;
    }
    /* Official audio workgroup (API 20+) DISABLED for v121 bisection: v120 still
       SIGILLed with gamepad monitors off, so either this or the inputmethod link
       is breaking libmhgugame's load. Re-enable one at a time once stable. */
    if (OH_AudioManager_GetAudioResourceManager(&hidden->resmgr) == AUDIOCOMMON_RESULT_SUCCESS && hidden->resmgr) {
        if (OH_AudioResourceManager_CreateWorkgroup(hidden->resmgr, "mhgu_audio", &hidden->workgroup) != AUDIOCOMMON_RESULT_SUCCESS)
            hidden->workgroup = NULL;
    }
    hidden->written = 0;
    hidden->read = 0;
    hidden->credited = 0;
    hidden->underflows = 0;
    hidden->overruns = 0;

    res = OH_AudioRenderer_Start(hidden->renderer);
    if (res != AUDIOSTREAM_SUCCESS) {
        return SDL_SetError("OH_AudioRenderer_Start failed: %d", (int) res);
    }

    SDL_LogInfo(SDL_LOG_CATEGORY_AUDIO, "OHOS audio: %d Hz, %d channels, F32, %d frames/buffer, %d slots",
                device->spec.freq, device->spec.channels, device->sample_frames, OHOS_RING_SLOTS);
    return true;
}

static void OHOS_DetectDevices(SDL_AudioDevice **default_playback, SDL_AudioDevice **default_recording)
{
    *default_playback = SDL_AddAudioDevice(false, DEFAULT_PLAYBACK_DEVNAME, NULL, (void *) 0x1);
    (void) default_recording; /* no recording support */
}

static bool OHOS_Init(SDL_AudioDriverImpl *impl)
{
    impl->DetectDevices = OHOS_DetectDevices;
    impl->OpenDevice = OHOS_OpenDevice;
    impl->CloseDevice = OHOS_CloseDevice;
    impl->WaitDevice = OHOS_WaitDevice;
    impl->PlayDevice = OHOS_PlayDevice;
    impl->GetDeviceBuf = OHOS_GetDeviceBuf;

    impl->OnlyHasDefaultPlaybackDevice = true;
    impl->HasRecordingSupport = false;
    return true;
}

AudioBootStrap OHOSAUDIO_bootstrap = {
    "ohos", "OHOS audio driver (OHAudio)", OHOS_Init, false, true
};

#endif /* SDL_AUDIO_DRIVER_OHOS */
