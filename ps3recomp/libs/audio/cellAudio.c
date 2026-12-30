/*
 * ps3recomp - cellAudio HLE implementation
 *
 * Real audio mixing and output. A background mixing thread reads audio data
 * from each active port's buffer in guest memory, mixes them, and outputs
 * to the host audio device.
 *
 * Backend selection:
 *   - Windows default: WASAPI (via mmdeviceapi)
 *   - Everywhere else / if PS3RECOMP_AUDIO_USE_SDL2 defined: SDL2 audio
 *
 * Define PS3RECOMP_AUDIO_USE_SDL2 to force SDL2 backend on Windows.
 */

#include "../../runtime/memory/vm.h"   /* vm_commit */
/* local: 1 = normal; the overlay turns it down while a skipped comic fades out (rsx_ui_overlay.c skip_tick) */
volatile float g_audio_fade = 1.0f;
#include "cellAudio.h"
#include "audio_limiter.h"
#include "../../runtime/ppu/ppu_memory.h"   /* vm_base, vm_read64, vm_write32 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>
#include <math.h>
#include <time.h>    /* v145 */

/* Event-queue push/lookup (runtime/syscalls/sys_event.c). Forward-declared
 * rather than including sys_event.h to avoid pulling PPU context/syscall
 * table types into the HLE audio module. */
extern int      sys_event_queue_push_by_id(uint32_t queue_id,
                                            uint64_t source, uint64_t data1,
                                            uint64_t data2,  uint64_t data3);
extern uint32_t sys_event_find_queue_by_key(uint64_t key);
extern uint32_t sys_event_queue_create_direct(uint64_t key, int32_t size);

/* ---------------------------------------------------------------------------
 * Backend selection
 * -----------------------------------------------------------------------*/

#if defined(PS3RECOMP_AUDIO_USE_SDL2)
  #define AUDIO_BACKEND_SDL2    1
  #define AUDIO_BACKEND_WASAPI  0
#elif defined(_WIN32)
  #define AUDIO_BACKEND_SDL2    0
  #define AUDIO_BACKEND_WASAPI  1
#else
  #define AUDIO_BACKEND_SDL2    1
  #define AUDIO_BACKEND_WASAPI  0
#endif

#if AUDIO_BACKEND_WASAPI
  #ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
  #endif
  #include <windows.h>
  #include <mmdeviceapi.h>
  #include <audioclient.h>
  #include <mmreg.h>          /* WAVEFORMATEXTENSIBLE (mix-format logging) */

  /* v247: older SDK headers lack these (values from audiosessiontypes.h). */
  #ifndef AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM
    #define AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM      0x80000000
  #endif
  #ifndef AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY
    #define AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY 0x08000000
  #endif
  #include <process.h>

  /* Define WASAPI COM GUIDs (avoids needing uuid.lib linkage for these) */
  #ifdef __cplusplus
    #define GUID_SECT
  #else
    #define GUID_SECT
  #endif
  #ifndef DEFINE_AUDIO_GUID
    #ifdef INITGUID
      #define DEFINE_AUDIO_GUID(name, l, w1, w2, b1, b2, b3, b4, b5, b6, b7, b8) \
              const GUID name = { l, w1, w2, { b1, b2, b3, b4, b5, b6, b7, b8 } }
    #else
      #define DEFINE_AUDIO_GUID(name, l, w1, w2, b1, b2, b3, b4, b5, b6, b7, b8) \
              const GUID name = { l, w1, w2, { b1, b2, b3, b4, b5, b6, b7, b8 } }
    #endif
  #endif
  DEFINE_AUDIO_GUID(ps3r_CLSID_MMDeviceEnumerator, 0xBCDE0395,0xE52F,0x467C,0x8E,0x3D,0xC4,0x57,0x92,0x91,0x69,0x2E);
  DEFINE_AUDIO_GUID(ps3r_IID_IMMDeviceEnumerator,  0xA95664D2,0x9614,0x4F35,0xA7,0x46,0xDE,0x8D,0xB6,0x36,0x17,0xE6);
  DEFINE_AUDIO_GUID(ps3r_IID_IAudioClient,         0x1CB9AD4C,0xDBFA,0x4c32,0xB1,0x78,0xC2,0xF5,0x68,0xA7,0x03,0xB2);
  DEFINE_AUDIO_GUID(ps3r_IID_IAudioRenderClient,   0xF294ACFC,0x3146,0x4483,0xA7,0xBF,0xAD,0xDC,0xA7,0xC2,0x60,0xE2);

  /* Map to the names used in the code */
  #define IID_IMMDeviceEnumerator  ps3r_IID_IMMDeviceEnumerator
  #define CLSID_MMDeviceEnumerator ps3r_CLSID_MMDeviceEnumerator
  #define IID_IAudioClient         ps3r_IID_IAudioClient
  #define IID_IAudioRenderClient   ps3r_IID_IAudioRenderClient
#endif

#if AUDIO_BACKEND_SDL2
  #include <SDL2/SDL.h>
#endif

/* Portable threading */
#ifdef _WIN32
  #include <windows.h>
  typedef HANDLE thread_t;
  typedef CRITICAL_SECTION mutex_t;
  #define mutex_init(m)    InitializeCriticalSection(m)
  #define mutex_destroy(m) DeleteCriticalSection(m)
  #define mutex_lock(m)    EnterCriticalSection(m)
  #define mutex_unlock(m)  LeaveCriticalSection(m)
#else
  #include <pthread.h>
  #include <unistd.h>
  #include <time.h>
  typedef pthread_t thread_t;
  typedef pthread_mutex_t mutex_t;
  #define mutex_init(m)    pthread_mutex_init(m, NULL)
  #define mutex_destroy(m) pthread_mutex_destroy(m)
  #define mutex_lock(m)    pthread_mutex_lock(m)
  #define mutex_unlock(m)  pthread_mutex_unlock(m)
#endif

/* ---------------------------------------------------------------------------
 * Internal state
 * -----------------------------------------------------------------------*/

/* Per-port audio buffer allocated on the host side.
 * In a full emulator these would be in guest VM memory; here we allocate
 * host buffers and expose their addresses through portAddr/readIndexAddr. */
#define AUDIO_PORT_BUF_MAX  (CELL_AUDIO_BLOCK_32 * CELL_AUDIO_BLOCK_SAMPLES * CELL_AUDIO_PORT_8CH)

typedef struct {
    int                  in_use;
    int                  running;
    CellAudioPortParam   param;
    float*               buffer;        /* host audio buffer (float samples) */
    u32                  buf_size;       /* buffer size in bytes */
    u64                  read_index;     /* current read position (block index) */
    u64                  write_index;    /* where the game is writing */
    /* For address reporting to guest */
    u64                  port_addr;      /* guest-visible buffer address */
    u64                  read_idx_addr;  /* guest-visible read index address */
} AudioPortSlot;

static int            s_audio_initialized = 0;
static AudioPortSlot  s_ports[CELL_AUDIO_PORT_MAX];

/* Event queue notification */
typedef struct {
    int  in_use;
    u64  key;
} AudioNotifySlot;
static AudioNotifySlot s_notify_queues[CELL_AUDIO_MAX_NOTIFY_EVENT_QUEUES];

/* Timestamp anchor for cellAudioGetPortTimestamp (microseconds, set at init) */
static u64            s_audio_start_us = 0;

/* Mixing thread */
static unsigned long long g_audio_dropped;   /* frames the device had no room for */
static volatile int  s_mix_thread_running = 0;
static thread_t      s_mix_thread;
#ifndef _WIN32
/* Is s_mix_thread a thread that exists and has not been joined? The Win32
 * branch asks that of the HANDLE itself, which it nulls after closing;
 * pthread_t has no such value, so carry the flag. */
static int           s_mix_thread_live = 0;
#endif
static mutex_t       s_audio_mutex;

/* Output mix buffer (stereo, one block worth) */
static float s_mix_buffer[CELL_AUDIO_BLOCK_SAMPLES * 2];

/* ---------------------------------------------------------------------------
 * Host audio output backend
 * -----------------------------------------------------------------------*/

#if AUDIO_BACKEND_SDL2

static SDL_AudioDeviceID s_sdl_audio_dev = 0;

static int audio_backend_init(void)
{
    if (SDL_WasInit(SDL_INIT_AUDIO) == 0) {
        if (SDL_InitSubSystem(SDL_INIT_AUDIO) < 0) {
            printf("[cellAudio] SDL audio init failed: %s\n", SDL_GetError());
            return -1;
        }
    }

    SDL_AudioSpec want, have;
    memset(&want, 0, sizeof(want));
    want.freq     = CELL_AUDIO_SAMPLE_RATE;
    want.format   = AUDIO_F32SYS;
    want.channels = 2;
    want.samples  = CELL_AUDIO_BLOCK_SAMPLES;
    want.callback = NULL; /* We'll use SDL_QueueAudio */

    s_sdl_audio_dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    if (s_sdl_audio_dev == 0) {
        printf("[cellAudio] SDL_OpenAudioDevice failed: %s\n", SDL_GetError());
        return -1;
    }

    SDL_PauseAudioDevice(s_sdl_audio_dev, 0); /* Start playback */
    return 0;
}

static void audio_backend_shutdown(void)
{
    if (s_sdl_audio_dev) {
        SDL_CloseAudioDevice(s_sdl_audio_dev);
        s_sdl_audio_dev = 0;
    }
}

static void audio_backend_submit(const float* stereo_samples, u32 num_samples)
{
    if (s_sdl_audio_dev) {
        SDL_QueueAudio(s_sdl_audio_dev, stereo_samples,
                       num_samples * 2 * sizeof(float));
    }
}

/* SDL queues without bound: keep about four blocks ahead of the device. */
static int audio_backend_room(void)
{
    if (!s_sdl_audio_dev) return -1;
    return SDL_GetQueuedAudioSize(s_sdl_audio_dev) / (2 * sizeof(float)) <
           CELL_AUDIO_BLOCK_SAMPLES * 4 ? CELL_AUDIO_BLOCK_SAMPLES : 0;
}

static void audio_backend_wait(void) { SDL_Delay(1); }

static u32 audio_backend_queued_samples(void)
{
    if (s_sdl_audio_dev) {
        return SDL_GetQueuedAudioSize(s_sdl_audio_dev) / (2 * sizeof(float));
    }
    return 0;
}

static int audio_backend_queued(void)
{
    if (!s_sdl_audio_dev) return -1;
    return (int)(SDL_GetQueuedAudioSize(s_sdl_audio_dev) / (2 * sizeof(float)));
}

#endif /* AUDIO_BACKEND_SDL2 */

#if AUDIO_BACKEND_WASAPI

static IAudioClient*        s_wasapi_client = NULL;
static IAudioRenderClient*  s_wasapi_render = NULL;
static HANDLE               s_wasapi_event  = NULL;
static UINT32               s_wasapi_buf_frames = 0;

/* v247 no-audio fix.
 *
 * Before: the stream was opened shared-mode as 48 kHz stereo float WITHOUT
 * AUTOCONVERTPCM, so Initialize() returned AUDCLNT_E_UNSUPPORTED_FORMAT
 * (0x88890008) whenever the Windows mix format was anything else (44.1 / 96 /
 * 192 kHz, 5.1 / 7.1), cellAudioInit "continued silently" and the game had no
 * sound at all. Users fixed it by setting the speaker to 24 bit / 48000 Hz.
 * Now the audio engine converts (AUTOCONVERTPCM | SRC_DEFAULT_QUALITY); with
 * those flags GetBufferSize/GetCurrentPadding stay in OUR frames, so the
 * feeder code below is unchanged.
 *
 * Device loss (AUDCLNT_E_DEVICE_INVALIDATED: default device changed, headset
 * plugged, sleep): every backend call (submit/room/queued/wait) runs on the
 * mixer thread, so audio_backend_room() reopens the default device there,
 * at most once every 2 s. cellAudioQuit stops that thread before
 * audio_backend_shutdown(), so the two never race. */
static volatile LONG s_wasapi_lost = 0;
static DWORD         s_wasapi_last_reinit = 0;
static int           s_wasapi_reinit_tries = 0;
static int           s_wasapi_quiet = 0;   /* mute init logs on repeated retries */

#define WASAPI_LOG(...) do { if (!s_wasapi_quiet) fprintf(stderr, __VA_ARGS__); } while (0)

static void wasapi_note_hr(HRESULT hr)
{
    if (hr == AUDCLNT_E_DEVICE_INVALIDATED || hr == AUDCLNT_E_SERVICE_NOT_RUNNING) {
        if (InterlockedExchange(&s_wasapi_lost, 1) == 0)
            fprintf(stderr, "[cellAudio] audio device lost (0x%08lX) -- reopening the default device\n",
                    (unsigned long)hr);
    }
}

/* Fresh IAudioClient on the current default render endpoint. */
static HRESULT wasapi_activate_default(IAudioClient** out)
{
    *out = NULL;
    IMMDeviceEnumerator* enumerator = NULL;
    HRESULT hr = CoCreateInstance(&CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL,
                                  &IID_IMMDeviceEnumerator, (void**)&enumerator);
    if (FAILED(hr)) {
        WASAPI_LOG("[cellAudio] Failed to create device enumerator: 0x%08lX\n", (unsigned long)hr);
        return hr;
    }

    IMMDevice* device = NULL;
    hr = enumerator->lpVtbl->GetDefaultAudioEndpoint(enumerator, eRender, eConsole, &device);
    enumerator->lpVtbl->Release(enumerator);
    if (FAILED(hr)) {
        WASAPI_LOG("[cellAudio] Failed to get default audio endpoint: 0x%08lX%s\n", (unsigned long)hr,
                   hr == (HRESULT)0x80070490 ? " (no playback device)" : "");
        return hr;
    }

    hr = device->lpVtbl->Activate(device, &IID_IAudioClient, CLSCTX_ALL, NULL, (void**)out);
    device->lpVtbl->Release(device);
    if (FAILED(hr)) {
        WASAPI_LOG("[cellAudio] Failed to activate audio client: 0x%08lX\n", (unsigned long)hr);
        *out = NULL;
    }
    return hr;
}

static void wasapi_log_mix_format(IAudioClient* c)
{
    WAVEFORMATEX* mix = NULL;
    if (FAILED(c->lpVtbl->GetMixFormat(c, &mix)) || !mix) return;
    unsigned valid = mix->wBitsPerSample;
    unsigned long mask = 0;
    const char* kind = mix->wFormatTag == WAVE_FORMAT_IEEE_FLOAT ? "float"
                     : mix->wFormatTag == WAVE_FORMAT_PCM        ? "pcm" : "?";
    if (mix->wFormatTag == WAVE_FORMAT_EXTENSIBLE && mix->cbSize >= 22) {
        const WAVEFORMATEXTENSIBLE* x = (const WAVEFORMATEXTENSIBLE*)mix;
        valid = x->Samples.wValidBitsPerSample;
        mask  = (unsigned long)x->dwChannelMask;
        kind  = x->SubFormat.Data1 == WAVE_FORMAT_IEEE_FLOAT ? "ext-float"
              : x->SubFormat.Data1 == WAVE_FORMAT_PCM        ? "ext-pcm" : "ext-?";
    }
    WASAPI_LOG("[cellAudio] device mix format: %lu Hz, %u ch (mask 0x%lX), %u-bit (%u valid) %s\n",
               (unsigned long)mix->nSamplesPerSec, (unsigned)mix->nChannels, mask,
               (unsigned)mix->wBitsPerSample, valid, kind);
    CoTaskMemFree(mix);
}

static int audio_backend_init(void)
{
    HRESULT hr;

    hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) {
        WASAPI_LOG("[cellAudio] CoInitializeEx failed: 0x%08lX\n", (unsigned long)hr);
        return -1;
    }

    if (FAILED(wasapi_activate_default(&s_wasapi_client)))
        return -1;
    wasapi_log_mix_format(s_wasapi_client);

    WAVEFORMATEX wfx;
    wfx.wFormatTag      = WAVE_FORMAT_IEEE_FLOAT;
    wfx.nChannels       = 2;
    wfx.nSamplesPerSec  = CELL_AUDIO_SAMPLE_RATE;
    wfx.wBitsPerSample  = 32;
    wfx.nBlockAlign     = wfx.nChannels * (wfx.wBitsPerSample / 8);
    wfx.nAvgBytesPerSec = wfx.nSamplesPerSec * wfx.nBlockAlign;
    wfx.cbSize          = 0;

    /* 60 ms. The device reads its buffer in period-sized chunks (~10 ms); with
     * only 20 ms of room the clock-paced feeder below had to drop blocks. */
    REFERENCE_TIME buf_duration = 600000; /* 60ms in 100ns units */
    s_wasapi_event = CreateEventW(NULL, FALSE, FALSE, NULL);

    /* Most to least preferred. The no-convert entries keep the old behaviour
     * for a system that rejects the convert flags (works at a 48 kHz mix). A
     * failed Initialize leaves the client unusable, so each retry gets a fresh
     * one from wasapi_activate_default(). */
    #define WASAPI_CONV_FLAGS (AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY)
    static const DWORD k_flags[4] = {
        AUDCLNT_STREAMFLAGS_EVENTCALLBACK | WASAPI_CONV_FLAGS,
        WASAPI_CONV_FLAGS,
        AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
        0
    };
    DWORD used = 0;
    hr = E_FAIL;
    for (int i = 0; i < 4; i++) {
        if (i > 0) {
            if (s_wasapi_client) { s_wasapi_client->lpVtbl->Release(s_wasapi_client); s_wasapi_client = NULL; }
            if (FAILED(wasapi_activate_default(&s_wasapi_client))) { hr = E_FAIL; break; }
        }
        used = k_flags[i];
        if (!s_wasapi_event) used &= ~(DWORD)AUDCLNT_STREAMFLAGS_EVENTCALLBACK;
        hr = s_wasapi_client->lpVtbl->Initialize(s_wasapi_client, AUDCLNT_SHAREMODE_SHARED,
                                                 used, buf_duration, 0, &wfx, NULL);
        if (SUCCEEDED(hr)) break;
        WASAPI_LOG("[cellAudio] WASAPI Initialize(flags 0x%08lX) failed: 0x%08lX%s\n",
                   (unsigned long)used, (unsigned long)hr,
                   hr == AUDCLNT_E_UNSUPPORTED_FORMAT ? " (unsupported format)" : "");
    }

    if (FAILED(hr) || !s_wasapi_client) {
        WASAPI_LOG("[cellAudio] WASAPI Initialize failed: 0x%08lX -- NO AUDIO. Workaround: set the Windows "
                   "speaker Default Format to 24 bit, 48000 Hz\n", (unsigned long)hr);
        if (s_wasapi_client) { s_wasapi_client->lpVtbl->Release(s_wasapi_client); s_wasapi_client = NULL; }
        if (s_wasapi_event)  { CloseHandle(s_wasapi_event); s_wasapi_event = NULL; }
        return -1;
    }

    if (used & AUDCLNT_STREAMFLAGS_EVENTCALLBACK) {
        s_wasapi_client->lpVtbl->SetEventHandle(s_wasapi_client, s_wasapi_event);
    } else if (s_wasapi_event) {
        CloseHandle(s_wasapi_event);
        s_wasapi_event = NULL;
    }

    s_wasapi_client->lpVtbl->GetBufferSize(s_wasapi_client, &s_wasapi_buf_frames);

    hr = s_wasapi_client->lpVtbl->GetService(
        s_wasapi_client, &IID_IAudioRenderClient, (void**)&s_wasapi_render);
    if (FAILED(hr)) {
        WASAPI_LOG("[cellAudio] Failed to get render client: 0x%08lX\n", (unsigned long)hr);
        s_wasapi_client->lpVtbl->Release(s_wasapi_client);
        s_wasapi_client = NULL;
        if (s_wasapi_event) { CloseHandle(s_wasapi_event); s_wasapi_event = NULL; }
        return -1;
    }

    s_wasapi_client->lpVtbl->Start(s_wasapi_client);
    WASAPI_LOG("[cellAudio] WASAPI open: %u Hz stereo f32, shared, %s, %s, buffer %u frames\n",
               (unsigned)CELL_AUDIO_SAMPLE_RATE,
               (used & AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM) ? "autoconvert" : "no-convert",
               (used & AUDCLNT_STREAMFLAGS_EVENTCALLBACK) ? "event" : "polled",
               (unsigned)s_wasapi_buf_frames);
    return 0;
}

static void audio_backend_shutdown(void)
{
    if (s_wasapi_client) {
        s_wasapi_client->lpVtbl->Stop(s_wasapi_client);
    }
    if (s_wasapi_render) {
        s_wasapi_render->lpVtbl->Release(s_wasapi_render);
        s_wasapi_render = NULL;
    }
    if (s_wasapi_client) {
        s_wasapi_client->lpVtbl->Release(s_wasapi_client);
        s_wasapi_client = NULL;
    }
    if (s_wasapi_event) {
        CloseHandle(s_wasapi_event);
        s_wasapi_event = NULL;
    }
    s_wasapi_buf_frames = 0;
}

/* Mixer thread only. Reopen the default device after a loss, rate-limited
 * to one attempt every 2 s; logs are muted after the third failed attempt. */
static void wasapi_maybe_recover(void)
{
    if (!s_wasapi_lost) return;
    const DWORD now = GetTickCount();
    if (s_wasapi_reinit_tries > 0 && (DWORD)(now - s_wasapi_last_reinit) < 2000) return;
    s_wasapi_last_reinit = now;
    s_wasapi_reinit_tries++;

    audio_backend_shutdown();
    s_wasapi_quiet = s_wasapi_reinit_tries > 3;
    const int ok = audio_backend_init() == 0;
    s_wasapi_quiet = 0;

    if (ok) {
        fprintf(stderr, "[cellAudio] audio device reopened (attempt %d)\n", s_wasapi_reinit_tries);
        s_wasapi_reinit_tries = 0;
        InterlockedExchange(&s_wasapi_lost, 0);
    } else if (s_wasapi_reinit_tries <= 3) {
        fprintf(stderr, "[cellAudio] reopen attempt %d failed -- retrying every 2 s\n", s_wasapi_reinit_tries);
    }
}

static void audio_backend_submit(const float* stereo_samples, u32 num_samples)
{
    if (!s_wasapi_render || !s_wasapi_client) return;

    UINT32 padding = 0;
    HRESULT hr = s_wasapi_client->lpVtbl->GetCurrentPadding(s_wasapi_client, &padding);
    if (FAILED(hr)) { wasapi_note_hr(hr); return; }

    UINT32 available = s_wasapi_buf_frames - padding;
    if (num_samples > available) {
        g_audio_dropped += num_samples - available;
        num_samples = available;
    }
    if (num_samples == 0) return;

    BYTE* buf = NULL;
    hr = s_wasapi_render->lpVtbl->GetBuffer(s_wasapi_render, num_samples, &buf);
    if (SUCCEEDED(hr) && buf) {
        /* v219 AUDIO_MUTE=1 (unattended bench): same copy + timing, device told the buffer is silent. */
        static int s_mute = -1; if (s_mute < 0) { const char* e = getenv("AUDIO_MUTE"); s_mute = (e && *e == '1') ? 1 : 0; }
        memcpy(buf, stereo_samples, num_samples * 2 * sizeof(float));
        { static float was = 1.0f; const float to = g_audio_fade;   /* even steps over the buffer: no clicks */
          if (was != 1.0f || to != 1.0f) {
              float* o = (float*)buf;
              for (UINT32 i = 0; i < num_samples; i++) { const float g = was + (to - was) * (float)(i + 1) / (float)num_samples; o[2 * i] *= g; o[2 * i + 1] *= g; }
              was = to;
          } }
        hr = s_wasapi_render->lpVtbl->ReleaseBuffer(s_wasapi_render, num_samples, s_mute ? AUDCLNT_BUFFERFLAGS_SILENT : 0);
        if (FAILED(hr)) wasapi_note_hr(hr);
    } else if (FAILED(hr)) {
        wasapi_note_hr(hr);
    }
}

/* Frames the device can take right now; -1 with no device open. */
static int audio_backend_room(void)
{
    wasapi_maybe_recover();
    if (!s_wasapi_client) return -1;
    UINT32 padding = 0;
    const HRESULT hr = s_wasapi_client->lpVtbl->GetCurrentPadding(s_wasapi_client, &padding);
    if (FAILED(hr)) {
        /* Device gone (AUDCLNT_E_DEVICE_INVALIDATED on a default-device
         * change, sleep, ...): pace on the clock rather than spin; the next
         * call reopens the device (wasapi_maybe_recover). */
        wasapi_note_hr(hr);
        static int _n = 0; if ((_n < 4 && _n++ < 4))
            fprintf(stderr, "[cellAudio] GetCurrentPadding failed 0x%08lX -- clock pacing%c", (unsigned long)hr, 10);
        return -1;
    }
    return (int)(s_wasapi_buf_frames - padding);
}

/* Block until the device has consumed some of its buffer. */
static void audio_backend_wait(void)
{
    if (s_wasapi_event) WaitForSingleObject(s_wasapi_event, 10);
    else Sleep(1);
}

/* Frames queued in the device and not yet played; -1 with no device. */
static int audio_backend_queued(void)
{
    if (!s_wasapi_client) return -1;
    UINT32 padding = 0;
    const HRESULT hr = s_wasapi_client->lpVtbl->GetCurrentPadding(s_wasapi_client, &padding);
    if (FAILED(hr)) { wasapi_note_hr(hr); return -1; }
    return (int)padding;
}


#endif /* AUDIO_BACKEND_WASAPI */

/* ---------------------------------------------------------------------------
 * Mixing
 * -----------------------------------------------------------------------*/

/* Guest PCM is BIG-ENDIAN float32; the port buffer is a raw vm_base view, so
 * every sample must be byte-swapped before use. Reading it as a host float
 * turned the whole mix into denormal noise -- silence after clipping (LBP
 * had a verified end-to-end pipeline with no audible output). */
static inline float ld_be_f32(const float* p)
{
    u32 v;
    memcpy(&v, p, 4);
    v = (v >> 24) | ((v >> 8) & 0xFF00u) | ((v << 8) & 0xFF0000u) | (v << 24);
    float f;
    memcpy(&f, &v, 4);
    return f;
}

/* v60 elastic consumption: a port that was playing (non-zero blocks recently) whose
 * block at the read index is still all-zero means the guest producer (brbDriver +
 * its SPURS mix workload) has not written it yet. On a PS3 that never happens; here
 * a busy frame can delay the producer a few ms, and the firmware-style clear made
 * the late block play as a hole = the "stuttering" audio. The mixer now waits for
 * it (bounded, only while the device has slack queued). */
static int s_port_recent[CELL_AUDIO_PORT_MAX];
static unsigned long long s_n_late_waits, s_n_late_gaps, s_late_wait_us;

/* v145 AUDIO_PLC (default 1; 0 = off): hole concealment. play144's [FREEZE] dumps at every hole streak show the
 * PPU side of the sound engine idle/waiting and the SPU mixer (inst1 w3) busy: in the heaviest moments the mixer
 * simply runs below real time (up to 27% silent per 5 s), so some holes cannot be avoided yet. A hole used to be a
 * hard cut to silence and a hard restart = the crackle. Now the first missing block of a port replays its last
 * good block TIME-REVERSED (starts on the exact last sample -> no step) with a fade to zero, further missing blocks
 * are silent, and the first good block after a hole fades in over 64 samples. Holes become soft dips. */
/* v147: PLC history = last 4 delivered blocks (stereo). AUDIO_PLC_MODE selects the concealment:
 *   3 (default) block repeat: ONE long stretch (>= 384 frames, 8..20 ms) of already-played audio, picked by
 *     waveform match at the join, is played again in place of the missing block (WSOLA-style time stretch);
 *     full level for 2 missing blocks, faded out over the 3rd, silence after; raised-cosine 128-frame
 *     crossfade into the next delivered block. No short periods are ever looped.
 *   2 v146 pitch-period loop (40..480 frames looped). play146: ROOT CAUSE of the "8-bit/arcade" sound -- in
 *     fights 20-30 holes/s, each filled by a 1..10 ms period looped at full level = a buzzy square-ish tone
 *     over ~10-16% of the output. Kept only for A/B.
 *   1 v145 time-reversed fade + 64-frame fade-in.
 * AUDIO_PLC=0 still turns concealment off entirely. */
#define PLC_HB 4
static float s_plc_hist[CELL_AUDIO_PORT_MAX][CELL_AUDIO_BLOCK_SAMPLES * 2 * PLC_HB];
static u32 s_plc_L[CELL_AUDIO_PORT_MAX], s_plc_pos[CELL_AUDIO_PORT_MAX];
static float s_plc_dc[CELL_AUDIO_PORT_MAX][2];
static float s_plc_tmp[CELL_AUDIO_BLOCK_SAMPLES * 2];
static int s_plc_run[CELL_AUDIO_PORT_MAX], s_plc_have[CELL_AUDIO_PORT_MAX];
static unsigned long long s_n_plc_conceal, s_n_plc_fadein;
static int audio_plc_on(void)
{
    static int on = -1;
    if (on < 0) { const char* e = getenv("AUDIO_PLC"); on = (e && *e == '0') ? 0 : 1; }
    return on;
}
static int audio_plc_mode(void)
{
    static int m = -1;
    if (m < 0) {
        const char* e = getenv("AUDIO_PLC_MODE"); m = e ? atoi(e) : 3; if (m < 1 || m > 3) m = 3;
        fprintf(stderr, "[audio] v147 PLC %s, mode %d (%s)\n", audio_plc_on() ? "on" : "OFF", m,
                m == 3 ? "block repeat + crossfade" : m == 2 ? "v146 pitch loop" : "v145 reverse fade");
    }
    return m;
}
/* mode 3 gain at t blocks into a gap: 1 for the first 2 blocks, linear fade over the 3rd */
static inline float plc3_gain(float t) { return t < 2.0f ? 1.0f : (t >= 3.0f ? 0.0f : 3.0f - t); }

/* v138 consumption lag (ABX 0x20; AUDIO_LAG_BLOCKS, default 2): the read index published to the guest advances
 * exactly as before, but the mixer consumes (reads, clears) the block that is LAG blocks BEHIND it. The guest
 * keeps writing relative to the published index, so every block gets LAG more periods (5.33 ms each) before it
 * is played. play137: in heavy scenes the producer delivered ~187 blocks/s (= real time) but often a few ms late
 * at the moment of consumption -> up to 268 "late holes" per 5 s. Costs LAG x 5.33 ms of latency. */
static u32 audio_lag_blocks(void)
{
    extern volatile int g_abx;
    static int lag = -1;
    if (lag < 0) { const char* e = getenv("AUDIO_LAG_BLOCKS"); lag = e ? atoi(e) : 2; if (lag < 0) lag = 0; if (lag > 4) lag = 4; }
    (void)g_abx;
    { static int on = -1; if (on < 0) { const char* e = getenv("AUDIO_LAG_ON"); on = (e && *e == '1') ? 1 : 0; }
      return on ? (u32)lag : 0u; }   /* v139: off by default (play138: no gain); ABX 0x20 is the eager mode now */
}
static inline u32 audio_cons_block(const AudioPortSlot* port, u32 nblock)
{
    const u32 lag = audio_lag_blocks() % nblock;
    return (u32)((port->read_index + nblock - lag) % nblock);
}

static int audio_block_empty(const float* src, u32 nfloats)
{
    const u32* w = (const u32*)src;
    for (u32 i = 0; i < nfloats; i++) if (w[i] & ~0x80u) return 0;   /* v145: -0.0 (the sentinel) is silence too */
    return 1;
}

/* v145 AUDIO_SENTINEL (default 1; 0 = off): consumed blocks are cleared to -0.0f (BE 80 00 00 00) instead of +0.
 * Numerically silence (and -0 + x == x for a producer that accumulates), but it lets the mixer tell a block the
 * producer has NOT written yet (still all -0) from one it wrote as silence (+0). play144: holes came in runs of
 * exactly 8 blocks (= the whole port ring, 43 ms) -- once the consumer overtakes a late producer, a full ring is
 * lost. Now a missing block STALLS that port instead (read index not advanced, nothing cleared; the output is
 * concealed), so a late producer loses only the time it is late. Bounded by AUDIO_STALL_MAX blocks (default 24 =
 * 128 ms): after that the producer is taken as stopped and the port advances as before. Self-protection: 3 such
 * give-ups within 5 s (a producer that waits for +0 clears would stop dead) -> sentinel off for the session. */
static int s_sent = -1;
static int s_sent_off_n; static unsigned long long s_sent_off_t;   /* v249 */
static int s_stall_run[CELL_AUDIO_PORT_MAX];
static unsigned long long s_n_stall, s_n_stall_giveup;
static int audio_sent_on(void)
{
    if (s_sent < 0) { const char* e = getenv("AUDIO_SENTINEL"); s_sent = (e && *e == '0') ? 0 : 1; }
    return s_sent;
}
static int audio_stall_max(void)
{
    static int m = -1;
    if (m < 0) { const char* e = getenv("AUDIO_STALL_MAX"); m = e ? atoi(e) : 24; if (m < 0) m = 0; }
    return m;
}
static int audio_block_unwritten(const float* src, u32 nfloats)
{
    const u32* w = (const u32*)src;
    for (u32 i = 0; i < nfloats; i++) if (w[i] != 0x80u) return 0;
    return 1;
}
/* "the producer has not delivered this block": exact with the sentinel, else the old all-zero heuristic */
static int audio_block_missing(const float* src, u32 nfloats)
{
    return audio_sent_on() ? audio_block_unwritten(src, nfloats) : audio_block_empty(src, nfloats);
}
static void audio_block_clear(float* src, u32 nfloats)
{
    if (audio_sent_on()) { u32* w = (u32*)src; for (u32 i = 0; i < nfloats; i++) w[i] = 0x80u; }
    else memset(src, 0, nfloats * sizeof(float));
}

static int audio_ports_late(void)
{
    int late = 0;
    mutex_lock(&s_audio_mutex);
    for (int p = 0; p < CELL_AUDIO_PORT_MAX && !late; p++) {
        AudioPortSlot* port = &s_ports[p];
        if (!port->in_use || !port->running || !port->buffer || s_port_recent[p] <= 0) continue;
        u32 nch = (u32)port->param.nChannel, nblock = (u32)port->param.nBlock;
        if (!nblock) continue;
        const float* src = port->buffer + audio_cons_block(port, nblock) * CELL_AUDIO_BLOCK_SAMPLES * nch;   /* v138 lag */
        if (audio_block_missing(src, CELL_AUDIO_BLOCK_SAMPLES * nch)) late = 1;
    }
    mutex_unlock(&s_audio_mutex);
    return late;
}

/* v139: every recently-playing port already holds the block at its consumption index, and at least one
 * port has data -> the mixer may consume it ahead of the clock (eager mode). */
static int audio_ports_ready(void)
{
    int have = 0;
    mutex_lock(&s_audio_mutex);
    for (int p = 0; p < CELL_AUDIO_PORT_MAX; p++) {
        AudioPortSlot* port = &s_ports[p];
        if (!port->in_use || !port->running || !port->buffer) continue;
        u32 nch = (u32)port->param.nChannel, nblock = (u32)port->param.nBlock;
        if (!nblock) continue;
        const float* src = port->buffer + audio_cons_block(port, nblock) * CELL_AUDIO_BLOCK_SAMPLES * nch;
        if (audio_block_missing(src, CELL_AUDIO_BLOCK_SAMPLES * nch)) { if (s_port_recent[p] > 0) { have = 0; break; } }
        else if (!audio_block_empty(src, CELL_AUDIO_BLOCK_SAMPLES * nch)) have = 1;
    }
    mutex_unlock(&s_audio_mutex);
    return have;
}

/* v249 clip stats (printed with AUDIO_RATE as [audio-clip]): samples the final clamp cut, blocks with any cut,
 * peak of the stereo mix before the clamp, and the peak of the game's own port data (all channels, before the
 * 7.1 -> stereo downmix) -- tells "the game's mix is hot" from "our downmix gain pushes it over". */
static unsigned long long s_n_clip, s_n_clip_blk;
volatile unsigned long long g_audio_wav_blk;   /* v249: blocks written to AUDIO_WAV so far (256 stereo frames each) */
static float s_clip_peak, s_port_peak[CELL_AUDIO_PORT_MAX];
/* AUDIO_LIMITER (default 1; 0 = cut loud peaks off, as before): see audio_limiter.h */
static AudioLimiter s_lim;
static unsigned long long s_n_lim_blk;
static float s_lim_low = 1.0f;
static int audio_limiter_on(void)
{
    static int v = -1;
    if (v < 0) { const char* e = getenv("AUDIO_LIMITER"); v = (e && *e == '0') ? 0 : 1;
                 fprintf(stderr, "[audio] limiter for loud scenes %s (AUDIO_LIMITER)%c", v ? "ON" : "off", 10); }
    return v;
}
/* Mix one block from all active ports into s_mix_buffer (stereo float) */
static void audio_mix_one_block(void)
{
    if (s_sent == 0 && s_sent_off_n == 1 && (unsigned long long)time(NULL) - s_sent_off_t >= 20) {   /* v249 */
        s_sent = 1; s_sent_off_n = 1; s_sent_off_t = ~0ull >> 1;
        for (int q = 0; q < CELL_AUDIO_PORT_MAX; q++) s_stall_run[q] = 0;
        fprintf(stderr, "[audio] v249 sentinel back ON (stall on late blocks again)\n");
    }
    memset(s_mix_buffer, 0, sizeof(s_mix_buffer));

    mutex_lock(&s_audio_mutex);

    for (int p = 0; p < CELL_AUDIO_PORT_MAX; p++) {
        AudioPortSlot* port = &s_ports[p];
        /* Diagnostic: a port that HOLDS PCM but was never started is inaudible
         * by design -- flag it once so "no PortStart" vs "no data" is decidable
         * from the log (LBP's Bink movie audio port sat exactly there). */
        if (port->in_use && !port->running && port->buffer) {
            static u8 warned[CELL_AUDIO_PORT_MAX];
            if (!warned[p]) {
                u32 probe = (u32)(port->param.nBlock * CELL_AUDIO_BLOCK_SAMPLES *
                                  port->param.nChannel);
                int nz = 0;
                for (u32 s = 0; s < probe; s += 64) if (port->buffer[s] != 0.0f) { nz = 1; break; }
                if (nz) {
                    warned[p] = 1;
                    fprintf(stderr, "[cellAudio] port %d HAS DATA but never started"
                            " -- game withheld PortStart\n", p);
                }
            }
        }
        if (!port->in_use || !port->running || !port->buffer)
            continue;

        u32 nch    = (u32)port->param.nChannel;
        u32 nblock = (u32)port->param.nBlock;
        float level = port->param.level;
        if (level <= 0.0f) level = 1.0f;
        if (level > 1.0f) level = 1.0f;

        /* Read one block at the current read_index */
        u32 block_idx = audio_cons_block(port, nblock);   /* v138: read_index % nblock unless ABX 0x20 lag */
        u32 block_offset = block_idx * CELL_AUDIO_BLOCK_SAMPLES * nch;
        float* src = port->buffer + block_offset;
        const int blk_empty = audio_block_empty(src, CELL_AUDIO_BLOCK_SAMPLES * nch);   /* v145 PLC */
        { float pk = s_port_peak[p];   /* v249 */
          for (u32 i = 0; i < CELL_AUDIO_BLOCK_SAMPLES * nch; i++) { const float v = fabsf(ld_be_f32(&src[i])); if (v > pk && v < 1e6f) pk = v; }
          s_port_peak[p] = pk; }
        /* local: AUDIO_WAV8=<file> = the game's own port data, all channels, little-endian floats (ports 0 and 1 into <file>0 / 1) */
        if (nch == 8 && p < 2) {
            static const char* w8 = (const char*)-1; static FILE* wf[2];
            if (w8 == (const char*)-1) w8 = getenv("AUDIO_WAV8");
            if (w8 && *w8) {
                if (!wf[p]) { char nm[600]; snprintf(nm, sizeof nm, "%s%d", w8, p); wf[p] = fopen(nm, "wb"); }
                if (wf[p]) { static float t8[CELL_AUDIO_BLOCK_SAMPLES * 8]; for (u32 i = 0; i < CELL_AUDIO_BLOCK_SAMPLES * 8; i++) t8[i] = ld_be_f32(&src[i]); fwrite(t8, sizeof t8, 1, wf[p]); }
            }
        }
        const int hole = s_port_recent[p] > 0 && audio_block_missing(src, CELL_AUDIO_BLOCK_SAMPLES * nch);
        int stall = 0;
        if (hole && audio_sent_on()) {
            if (s_stall_run[p] < audio_stall_max()) { stall = 1; s_stall_run[p]++; s_n_stall++; }
            else {
                static unsigned long long s_gu_t0; static int s_gu_n;
                const unsigned long long now = (unsigned long long)time(NULL);
                if (now - s_gu_t0 > 5) { s_gu_t0 = now; s_gu_n = 0; }
                s_stall_run[p] = 0; s_port_recent[p] = 0; s_n_stall_giveup++;
                fprintf(stderr, "[audio] v145 port %d: producer silent for %d blocks -> advancing\n", p, audio_stall_max());
                if (++s_gu_n >= 3) {
                    /* v249: the first switch-off is only for 20 s (play_aud: 3 give-ups while the game was loading turned
                     * the stall protection off for the whole session, so every late block in the fights lost audio);
                     * a second one within the session (a producer that really waits for +0 clears) is for good. */
                    s_sent_off_n++; s_sent_off_t = now; s_gu_n = 0;
                    s_sent = 0;
                    for (int q = 0; q < CELL_AUDIO_PORT_MAX; q++) {
                        AudioPortSlot* pq = &s_ports[q];
                        if (!pq->in_use || !pq->buffer) continue;
                        u32* w = (u32*)pq->buffer;
                        const u32 nw = (u32)pq->param.nBlock * CELL_AUDIO_BLOCK_SAMPLES * (u32)pq->param.nChannel;
                        for (u32 i = 0; i < nw; i++) if (w[i] == 0x80u) w[i] = 0;
                    }
                    fprintf(stderr, "[audio] v145 sentinel OFF (3 producer give-ups in 5 s)%s\n",
                            s_sent_off_n == 1 ? "; v249: back on in 20 s" : "; v249: second time, off for the session");
                }
            }
        } else if (!hole) s_stall_run[p] = 0;

        /* AUDIO_PEAK diag: which blocks of this port's WHOLE ring hold data,
         * vs which block the read cursor is on -- distinguishes "writer never
         * writes" from "writer and reader cycle out of phase". */
        { static int s_pk = -1; if (s_pk < 0) s_pk = getenv("AUDIO_PEAK") ? 1 : 0;
          if (s_pk) { static _Thread_local unsigned _c;
            if ((++_c % 400) == 0) {
                char map[36]; u32 b;
                for (b = 0; b < nblock && b < 32; b++) {
                    const float* bp = port->buffer + b * CELL_AUDIO_BLOCK_SAMPLES * nch;
                    int nz = 0;
                    for (u32 s2 = 0; s2 < CELL_AUDIO_BLOCK_SAMPLES * nch; s2 += 16)
                        if (bp[s2] != 0.0f) { nz = 1; break; }
                    map[b] = nz ? '#' : '.';
                }
                map[b] = 0;
                fprintf(stderr, "[audio-ring] port %d ridx=%llu blk=%u ring=[%s]\n",
                        p, (unsigned long long)port->read_index, block_idx, map);
            } } }

        for (u32 s = 0; s < CELL_AUDIO_BLOCK_SAMPLES; s++) {
            float left, right;
            if (nch >= 2) {
                left  = ld_be_f32(&src[s * nch + 0]) * level;
                right = ld_be_f32(&src[s * nch + 1]) * level;
            } else {
                /* Mono: duplicate to both channels */
                left = right = ld_be_f32(&src[s]) * level;
            }

            /* If 7.1, mix center and other channels into stereo */
            if (nch == 8) {
                float center = ld_be_f32(&src[s * 8 + 2]) * level * 0.707f;
                float lfe    = ld_be_f32(&src[s * 8 + 3]) * level * 0.5f;
                float rl     = ld_be_f32(&src[s * 8 + 4]) * level * 0.5f;
                float rr     = ld_be_f32(&src[s * 8 + 5]) * level * 0.5f;
                float sl     = ld_be_f32(&src[s * 8 + 6]) * level * 0.3f;
                float sr     = ld_be_f32(&src[s * 8 + 7]) * level * 0.3f;
                left  += center + lfe + rl + sl;
                right += center + lfe + rr + sr;
            }

            s_plc_tmp[s * 2 + 0] = left;    /* v145: per-port block first, PLC below */
            s_plc_tmp[s * 2 + 1] = right;
        }
        if (audio_plc_on()) {
            const int mode = audio_plc_mode();
            const u32 NS = CELL_AUDIO_BLOCK_SAMPLES, HN = PLC_HB * NS;
            float* H = s_plc_hist[p];                 /* H[0..HN) frames, H[HN-1] = last frame played */
            if (hole) {
                const int k = s_plc_run[p];
                if (mode == 3) {
                    /* v147 block repeat (see s_plc_hist). */
                    const u32 TW = 64, XF = 128;
                    if (k == 0 && s_plc_have[p]) {
                        double et = 0;
                        for (u32 i = 0; i < TW; i++) { const float* a = &H[(HN - TW + i) * 2]; et += a[0] * a[0] + a[1] * a[1]; }
                        float bestc = -2.0f; u32 bestL = HN - TW;
                        for (u32 Lp = NS + XF; Lp + TW <= HN; Lp++) {
                            double c = 0, e = 0;
                            for (u32 i = 0; i < TW; i++) {
                                const float* a = &H[(HN - TW + i) * 2]; const float* b = &H[(HN - TW - Lp + i) * 2];
                                c += a[0] * b[0] + a[1] * b[1]; e += b[0] * b[0] + b[1] * b[1];
                            }
                            const float nc = (e > 1e-12 && et > 1e-12) ? (float)(c / sqrt(e * et)) : 0.0f;
                            if (nc > bestc) { bestc = nc; bestL = Lp; }
                        }
                        s_plc_L[p] = bestL; s_plc_pos[p] = 0;
                        /* residual step at the join (last played frame vs the frame before the copy): removed
                         * with a 32-frame decaying offset, so the splice starts without a click */
                        s_plc_dc[p][0] = H[(HN - 1) * 2 + 0] - H[(HN - bestL - 1) * 2 + 0];
                        s_plc_dc[p][1] = H[(HN - 1) * 2 + 1] - H[(HN - bestL - 1) * 2 + 1];
                        s_n_plc_conceal++;
                    }
                    if (s_plc_have[p] && s_plc_L[p]) {
                        const u32 Lp = s_plc_L[p];
                        for (u32 s = 0; s < NS; s++) {
                            const u32 pos = s_plc_pos[p] + s;
                            u32 src = HN - Lp + pos; while (src >= HN) src -= Lp;
                            const float g = plc3_gain((float)k + (float)s / (float)NS);
                            float d0 = 0, d1 = 0;
                            if (pos < 32) { const float w = 1.0f - (float)pos / 32.0f; d0 = s_plc_dc[p][0] * w; d1 = s_plc_dc[p][1] * w; }
                            s_plc_tmp[s * 2 + 0] = (H[src * 2 + 0] + d0) * g;
                            s_plc_tmp[s * 2 + 1] = (H[src * 2 + 1] + d1) * g;
                        }
                        s_plc_pos[p] += NS;
                    }
                } else if (mode == 2) {
                    /* v146 pitch-period loop over the last 2 blocks (A/B only; see s_plc_hist) */
                    if (k == 0 && s_plc_have[p]) {
                        const u32 TW = 64;
                        float bestc = -1e30f; u32 bestL = 0;
                        double et = 0; for (u32 i = 0; i < TW; i++) { const float* a = &H[(HN - TW + i) * 2]; et += a[0] * a[0] + a[1] * a[1]; }
                        for (u32 Lp = 40; Lp <= 448; Lp++) {
                            double c = 0, e = 0;
                            for (u32 i = 0; i < TW; i++) {
                                const float* a = &H[(HN - TW + i) * 2]; const float* b = &H[(HN - TW - Lp + i) * 2];
                                c += a[0] * b[0] + a[1] * b[1]; e += b[0] * b[0] + b[1] * b[1];
                            }
                            const float nc = (e > 1e-12 && et > 1e-12) ? (float)(c / sqrt(e * et)) : 0.0f;
                            if (nc > bestc) { bestc = nc; bestL = Lp; }
                        }
                        if (bestL == 0) bestL = NS;
                        s_plc_L[p] = bestL; s_plc_pos[p] = 0;
                        s_n_plc_conceal++;
                    }
                    if (s_plc_have[p] && s_plc_L[p]) {
                        const u32 Lp = s_plc_L[p];
                        for (u32 s = 0; s < NS; s++) {
                            const float t = (float)k + (float)s / (float)NS;
                            const float g = t < 2.0f ? 1.0f : (t >= 6.0f ? 0.0f : 1.0f - (t - 2.0f) / 4.0f);
                            const u32 src = HN - Lp + (s_plc_pos[p] % Lp);
                            s_plc_tmp[s * 2 + 0] = H[src * 2 + 0] * g;
                            s_plc_tmp[s * 2 + 1] = H[src * 2 + 1] * g;
                            s_plc_pos[p]++;
                        }
                    }
                } else {
                    /* v145: last block time-reversed with a fade to zero, further missing blocks silent */
                    if (k == 0 && s_plc_have[p]) {
                        const float* L = &H[(HN - NS) * 2];
                        for (u32 s = 0; s < NS; s++) {
                            const float g = 1.0f - (float)(s + 1) / (float)NS;
                            s_plc_tmp[s * 2 + 0] = L[(NS - 1 - s) * 2 + 0] * g;
                            s_plc_tmp[s * 2 + 1] = L[(NS - 1 - s) * 2 + 1] * g;
                        }
                        s_n_plc_conceal++;
                    }
                }
                s_plc_run[p]++;
            } else if (!blk_empty || s_plc_run[p] > 0) {
                if (s_plc_run[p] > 0) {
                    const u32 Lp = s_plc_L[p];
                    const float t0 = (float)s_plc_run[p];
                    if (mode == 3) {
                        const u32 XF = 128;
                        for (u32 s = 0; s < XF; s++) {
                            const float a = 0.5f - 0.5f * (float)cos(3.14159265358979 * ((double)s + 0.5) / (double)XF);
                            float c0 = 0, c1 = 0;
                            if (s_plc_have[p] && Lp) {
                                u32 src = HN - Lp + s_plc_pos[p] + s; while (src >= HN) src -= Lp;
                                const float g = plc3_gain(t0 + (float)s / (float)NS);
                                c0 = H[src * 2 + 0] * g; c1 = H[src * 2 + 1] * g;
                            }
                            s_plc_tmp[s * 2 + 0] = s_plc_tmp[s * 2 + 0] * a + c0 * (1.0f - a);
                            s_plc_tmp[s * 2 + 1] = s_plc_tmp[s * 2 + 1] * a + c1 * (1.0f - a);
                        }
                    } else if (mode == 2) {
                        const u32 XF = 96;
                        for (u32 s = 0; s < XF; s++) {
                            const float a = (float)(s + 1) / (float)(XF + 1);
                            float c0 = 0, c1 = 0;
                            if (s_plc_have[p] && Lp) {
                                const float t = t0 + (float)s / (float)NS;
                                const float g = t < 2.0f ? 1.0f : (t >= 6.0f ? 0.0f : 1.0f - (t - 2.0f) / 4.0f);
                                const u32 src = HN - Lp + ((s_plc_pos[p] + s) % Lp);
                                c0 = H[src * 2 + 0] * g; c1 = H[src * 2 + 1] * g;
                            }
                            s_plc_tmp[s * 2 + 0] = s_plc_tmp[s * 2 + 0] * a + c0 * (1.0f - a);
                            s_plc_tmp[s * 2 + 1] = s_plc_tmp[s * 2 + 1] * a + c1 * (1.0f - a);
                        }
                    } else {
                        for (u32 s = 0; s < 64; s++) {
                            const float g = (float)(s + 1) / 64.0f;
                            s_plc_tmp[s * 2 + 0] *= g; s_plc_tmp[s * 2 + 1] *= g;
                        }
                    }
                    s_n_plc_fadein++;
                }
                s_plc_run[p] = 0;
                memmove(H, H + NS * 2, (HN - NS) * 2 * sizeof(float));   /* history: last PLC_HB delivered blocks */
                memcpy(H + (HN - NS) * 2, s_plc_tmp, NS * 2 * sizeof(float));
                s_plc_have[p] = 1;
            }
        }
        for (u32 s = 0; s < CELL_AUDIO_BLOCK_SAMPLES * 2; s++) s_mix_buffer[s] += s_plc_tmp[s];

        /* Firmware clears a ring-buffer block after consuming it. Besides
         * preventing stale PCM from replaying when a producer stalls, the
         * cleared block is an observable consumption signal for producers. */
        if (hole) s_n_late_gaps++;
        if (stall) continue;   /* v145: keep the block slot and the read index -- the producer is only late */
        if (!blk_empty) s_port_recent[p] = 64;
        else if (s_port_recent[p] > 0) s_port_recent[p]--;
        audio_block_clear(src, CELL_AUDIO_BLOCK_SAMPLES * nch);

        /* Keep the monotonic counter for tags/timestamps, but publish the
         * ring slot to the guest. SurMixer multiplies this value by the block
         * size directly; an unbounded counter walks beyond the audio buffer. */
        port->read_index++;
        if (port->read_idx_addr)
            vm_write64((u32)port->read_idx_addr, port->read_index % nblock);
    }

    mutex_unlock(&s_audio_mutex);

    for (u32 i = 0; i < CELL_AUDIO_BLOCK_SAMPLES * 2; i++) { const float a = fabsf(s_mix_buffer[i]); if (a > s_clip_peak) s_clip_peak = a; }
    if (audio_limiter_on()) {
        const float low = audio_limiter_run(&s_lim, s_mix_buffer, CELL_AUDIO_BLOCK_SAMPLES);
        if (low < 1.0f) s_n_lim_blk++;
        if (low < s_lim_low) s_lim_low = low;
    }

    /* Clip to [-1.0, 1.0] */
    { unsigned nc = 0;
      for (u32 i = 0; i < CELL_AUDIO_BLOCK_SAMPLES * 2; i++) {
        if (s_mix_buffer[i] > 1.0f) { s_mix_buffer[i] = 1.0f; nc++; }
        if (s_mix_buffer[i] < -1.0f) { s_mix_buffer[i] = -1.0f; nc++; }
      }
      s_n_clip += nc; if (nc) s_n_clip_blk++; }
}

/* ---------------------------------------------------------------------------
 * Mixing thread
 * -----------------------------------------------------------------------*/

int cellAudio_is_notify_key(uint64_t key)
{
    if (!key) return 0;
    for (int i = 0; i < CELL_AUDIO_MAX_NOTIFY_EVENT_QUEUES; i++)
        if (s_notify_queues[i].in_use && (uint64_t)s_notify_queues[i].key == key) return 1;
    return 0;
}
static void audio_notify_event_queues(void)
{
    /* Push the audio-period event (data1 = CELL_AUDIO_EVENT_MIX = 0) to each
     * registered notify queue, so the game's audio loop (blocked on
     * sys_event_queue_receive) wakes once per block and writes the next one.
     * Resolve the queue by its ipc_key (set via cellAudioSetNotifyEventQueue). */
    for (int i = 0; i < CELL_AUDIO_MAX_NOTIFY_EVENT_QUEUES; i++) {
        if (!s_notify_queues[i].in_use) continue;
        uint32_t qid = sys_event_find_queue_by_key(s_notify_queues[i].key);
        if (qid)
            sys_event_queue_push_by_id(qid, s_notify_queues[i].key,
                                       0 /*CELL_AUDIO_EVENT_MIX*/, 0, 0);
    }
}

/* ---------------------------------------------------------------------------
 * Clock-paced mixing (2026-10-03, default; AUDIO_PACE=0 restores the old loops)
 *
 * The PS3 consumes exactly one 256-sample block from every port each 5.33 ms,
 * and a game's producer is written against that: it is woken by the audio
 * event and refills the block(s) just ahead of the read index. The old Windows
 * loop mixed whenever WASAPI had room, i.e. in bursts of 2-4 blocks every
 * device period (~10 ms) -- the read index jumped past blocks the producer had
 * not been woken to write yet, they played as silence, and audio came out
 * choppy. The old POSIX loop was not paced to real time at all.
 *
 * Now the guest-visible consumption runs on a steady clock, one block per
 * period, and the device is fed from that with a little silence pre-padding
 * whenever its queue runs dry (the jitter buffer). If the thread is held up for
 * more than AUDIO_MAX_CATCHUP_MS it skips time instead of bursting.
 * AUDIO_RATE=1 reports blocks/s, silent blocks, pads and device drops.
 * -----------------------------------------------------------------------*/
static uint64_t audio_now_ns(void)
{
#ifdef _WIN32
    static LARGE_INTEGER f; LARGE_INTEGER c;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (uint64_t)((double)c.QuadPart * 1e9 / (double)f.QuadPart);
#else
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
#endif
}
static void audio_sleep_short(uint64_t ns_left)
{
#ifdef _WIN32
    /* v59: Sleep(0) returns at once when nothing else at this (now TIME_CRITICAL) priority
     * is runnable, so the last 1.5 ms was a hot spin; yield the core instead. */
    if (ns_left > 1500000ull) Sleep(1); else SwitchToThread();
#else
    usleep(ns_left > 1500000ull ? 1000 : 200);
#endif
}

#define AUDIO_MAX_CATCHUP_MS 20
/* Host FIFO between the clock-paced mixer and the device. The device drains in
 * period-sized chunks; the FIFO absorbs that. Target fill: ~3 blocks. */
#define AUDIO_FIFO_BLOCKS 64          /* v148: 32 -> 64 (deeper AUDIO_AHEAD_BLOCKS allowed, up to 40) */
#define AUDIO_FIFO_DROP   48u         /* v148: drift-drop threshold 24 -> 48 blocks */
static float    s_fifo[AUDIO_FIFO_BLOCKS][CELL_AUDIO_BLOCK_SAMPLES * 2];
static unsigned s_fifo_r, s_fifo_w;          /* block counters, mixer thread only */
static unsigned long long s_n_pads, s_n_drops;

static void audio_fifo_push(const float* blk)
{
    if (s_fifo_w - s_fifo_r >= AUDIO_FIFO_DROP) { s_fifo_r++; s_n_drops++; }
    memcpy(s_fifo[s_fifo_w % AUDIO_FIFO_BLOCKS], blk, CELL_AUDIO_BLOCK_SAMPLES * 2 * sizeof(float));
    s_fifo_w++;
}

/* ---------------------------------------------------------------------------
 * v148 AUDIO_STRETCH (default 1; 0 = off): queue-driven WSOLA time stretch between the guest mix and the FIFO.
 * play147: in heavy fights the guest SPU mixer (inst1 w3, on its own reserved core, busy ~90% of wall) delivers
 * only 71-86% of real time for 5-15 s at a time (e.g. 937 output blocks, 260 of them holes = 677 real blocks in
 * 5 s). No buffer can ride that out; every missing block became a 5 ms concealment = "messed up" sound. Now, when
 * the host queue (FIFO + device) falls below AUDIO_STRETCH_LO_BLOCKS, the delivered audio is played slower
 * (pitch kept) by up to AUDIO_STRETCH_MAX (default 1.5x): WSOLA with 16 ms segments, 5.3 ms raised-cosine
 * overlaps and a +-5.3 ms waveform-similarity search. The queue then stays above zero and the hole path
 * (mode-3 concealment) is only the last resort. With the queue healthy the ratio is exactly 1 and the output is
 * bit-identical to the input (fixed lookahead of ST_HS+ST_OV = 1024 frames = 21 ms extra latency).
 * Log: "[audio-stretch]" next to every [audio-rate] line.
 * -----------------------------------------------------------------------*/
#define ST_HS   768                   /* synthesis hop = output frames per step */
#define ST_OV   256                   /* crossfade length */
#define ST_SEEK 256                   /* search radius */
#define ST_INCAP 8192                 /* input frames held (history + lookahead) */
static float     s_st_in[ST_INCAP * 2];
static long long s_st_base;           /* absolute input frame index of s_st_in[0] */
static int       s_st_len;            /* frames held */
static long long s_st_tail;           /* absolute input frame where the pending natural continuation starts */
static float     s_st_out[CELL_AUDIO_BLOCK_SAMPLES * 2];
static int       s_st_outn;
static float     s_st_tmp[ST_HS * 2];
static unsigned long long s_st_steps, s_st_sx_steps, s_st_added;
static double    s_st_rsum;
static float     s_st_rmax;
static int audio_stretch_on(void)
{
    static int on = -1;
    if (on < 0) { const char* e = getenv("AUDIO_STRETCH"); on = (e && *e == '0') ? 0 : 1; }
    return on;
}
static float audio_stretch_max(void)
{
    static float m = -1.0f;
    if (m < 0.0f) { const char* e = getenv("AUDIO_STRETCH_MAX"); m = e ? (float)atof(e) : 1.5f;
                    if (m < 1.0f) m = 1.0f;
                    if (m > 1.5f) m = 1.5f; }   /* 1.5 = ST_HS/(ST_HS-ST_SEEK): search geometry */
    return m;
}
static void st_emit(const float* fr, int n)
{
    while (n > 0) {
        int c = (int)CELL_AUDIO_BLOCK_SAMPLES - s_st_outn; if (c > n) c = n;
        memcpy(&s_st_out[s_st_outn * 2], fr, (size_t)c * 2 * sizeof(float));
        s_st_outn += c; fr += c * 2; n -= c;
        if (s_st_outn == (int)CELL_AUDIO_BLOCK_SAMPLES) { audio_fifo_push(s_st_out); s_st_outn = 0; }
    }
}
/* blk = one mixed block (stereo, 256 frames); q = frames queued downstream (FIFO + device) right now;
 * lo/mn = queue levels (frames) where stretching starts / reaches AUDIO_STRETCH_MAX; allow = 0 forces ratio 1 */
static void audio_stretch_push(const float* blk, long q, long lo, long mn, int allow)
{
    const u32 NS = CELL_AUDIO_BLOCK_SAMPLES;
    if (s_st_len + (int)NS > ST_INCAP) {             /* cannot happen (steps keep it < 2k frames); stay safe */
        st_emit(&s_st_in[(s_st_tail - s_st_base) * 2], (int)(s_st_base + s_st_len - s_st_tail));
        s_st_base += s_st_len; s_st_len = 0; s_st_tail = s_st_base;
    }
    memcpy(&s_st_in[s_st_len * 2], blk, NS * 2 * sizeof(float));
    s_st_len += (int)NS;
    const float rmax = audio_stretch_max();
    for (;;) {
        const long long end = s_st_base + s_st_len;
        if (s_st_tail + ST_HS + ST_OV > end) break;      /* fixed lookahead */
        const long qe = q + s_st_outn;
        float r = 1.0f;
        if (allow && rmax > 1.0f && qe < lo && lo > mn) {
            float f = (float)(lo - qe) / (float)(lo - mn); if (f > 1.0f) f = 1.0f;
            r = 1.0f + (rmax - 1.0f) * f;
            if (r < 1.02f) r = 1.0f;
        }
        long long Q = s_st_tail;                         /* r == 1: exact continuation */
        if (r > 1.0f) {
            const int Ha = (int)((float)ST_HS / r + 0.5f);
            const long long nom = s_st_tail - ST_HS + Ha;     /* previous segment start + analysis hop */
            const int gap = ST_HS - Ha;
            long long lo_q = nom - ST_SEEK; if (lo_q < s_st_base) lo_q = s_st_base;
            const long long hi_q = nom + (gap / 2 < ST_SEEK ? gap / 2 : ST_SEEK);
            if (hi_q >= lo_q) {
                const float* T = &s_st_in[(s_st_tail - s_st_base) * 2];
                double et = 0;
                for (int i = 0; i < ST_OV; i += 2) et += T[i * 2] * T[i * 2] + T[i * 2 + 1] * T[i * 2 + 1];
                float bestc = -2.0f; long long bestQ = hi_q;
                for (long long c = lo_q; c <= hi_q; c++) {
                    const float* S = &s_st_in[(c - s_st_base) * 2];
                    double xc = 0, es = 0;
                    for (int i = 0; i < ST_OV; i += 2) {
                        xc += T[i * 2] * S[i * 2] + T[i * 2 + 1] * S[i * 2 + 1];
                        es += S[i * 2] * S[i * 2] + S[i * 2 + 1] * S[i * 2 + 1];
                    }
                    const float nc = (es > 1e-12 && et > 1e-12) ? (float)(xc / sqrt(es * et)) : 0.0f;
                    if (nc > bestc) { bestc = nc; bestQ = c; }
                }
                Q = bestQ;
            }
        }
        if (Q == s_st_tail) {
            st_emit(&s_st_in[(Q - s_st_base) * 2], ST_HS);
        } else {
            const float* T = &s_st_in[(s_st_tail - s_st_base) * 2];
            const float* S = &s_st_in[(Q - s_st_base) * 2];
            for (int i = 0; i < ST_OV; i++) {
                const float w = 0.5f - 0.5f * (float)cos(3.14159265358979 * ((double)i + 0.5) / (double)ST_OV);
                s_st_tmp[i * 2 + 0] = T[i * 2 + 0] * (1.0f - w) + S[i * 2 + 0] * w;
                s_st_tmp[i * 2 + 1] = T[i * 2 + 1] * (1.0f - w) + S[i * 2 + 1] * w;
            }
            memcpy(&s_st_tmp[ST_OV * 2], &S[ST_OV * 2], (size_t)(ST_HS - ST_OV) * 2 * sizeof(float));
            st_emit(s_st_tmp, ST_HS);
            s_st_sx_steps++; s_st_added += (unsigned long long)(s_st_tail - Q);
        }
        s_st_steps++; s_st_rsum += r; if (r > s_st_rmax) s_st_rmax = r;
        q += ST_HS;
        s_st_tail = Q + ST_HS;
        {   /* the next search never reaches below Q (>= Q + ST_HS - gap - ST_SEEK >= Q) */
            const int drop = (int)(Q - s_st_base);
            if (drop > 0) {
                memmove(s_st_in, &s_st_in[drop * 2], (size_t)(s_st_len - drop) * 2 * sizeof(float));
                s_st_base = Q; s_st_len -= drop;
            }
        }
    }
}

static void audio_feed_device(int primed)
{
    static float s_silence[CELL_AUDIO_BLOCK_SAMPLES * 2];
    for (;;) {
        int room = audio_backend_room();
        if (room < 0) { s_fifo_r = s_fifo_w; return; }       /* no device: discard */
        if (room < CELL_AUDIO_BLOCK_SAMPLES) return;
        if (s_fifo_r != s_fifo_w) {
            audio_backend_submit(s_fifo[s_fifo_r % AUDIO_FIFO_BLOCKS], CELL_AUDIO_BLOCK_SAMPLES);
            s_fifo_r++;
            continue;
        }
        /* FIFO empty: only pad when the device itself is about to run dry. */
        int q = audio_backend_queued();
        if (primed && q >= 0 && q < CELL_AUDIO_BLOCK_SAMPLES) {
            audio_backend_submit(s_silence, CELL_AUDIO_BLOCK_SAMPLES); s_n_pads++;
        }
        return;
    }
}

/* local: SPU_JOBRING: listen for the "chirp" (one short pure 2.3-7.5 kHz tone, same test as _bench/chirp2.py) and save the sound jobs behind it */
static __declspec(noinline) void chirp_watch(const float* st)
{
    extern int ps3_jobring_on(void); extern void ps3_jobring_dump(int);
    static int on = -1, n, runs, hold; static float h[512], w[512], cs[512], sn[512], old[4]; static unsigned long long blk;
    if (on < 0) { on = ps3_jobring_on(); for (int i = 0; i < 512; i++) { w[i] = 0.5f - 0.5f * cosf(6.2831853f * i / 511.f); cs[i] = cosf(6.2831853f * i / 512.f); sn[i] = sinf(6.2831853f * i / 512.f); } }
    if (!on) return;
    memmove(h, h + 256, 256 * sizeof(float)); for (int i = 0; i < 256; i++) h[256 + i] = 0.5f * (st[2 * i] + st[2 * i + 1]);
    blk++; float q[55], tot = 1e-14f, pk = 0; int k = 0;
    for (int b = 0; b < 55; b++) { float a = 0, c = 0; for (int i = 0; i < 512; i++) { const float v = h[i] * w[i]; const int t = (i * (b + 25)) & 511; a += v * cs[t]; c += v * sn[t]; }
        const float p = (a * a + c * c) * (16.f / (512.f * 512.f)); q[b] = p; tot += p; if (p > pk) { pk = p; k = b; } }
    float near_ = 0; for (int b = k - 2; b <= k + 2; b++) if (b >= 0 && b < 55) near_ += q[b];
    float s2[55]; memcpy(s2, q, sizeof s2); for (int i = 1; i < 55; i++) { const float v = s2[i]; int j = i; while (j && s2[j - 1] > v) { s2[j] = s2[j - 1]; j--; } s2[j] = v; }
    const float lev = sqrtf(pk); const int hit = lev > 0.022f && pk > 144.f * s2[27] && near_ > 0.8f * tot && old[0] < lev * 0.4f;
    old[0] = old[1]; old[1] = old[2]; old[2] = old[3]; old[3] = lev; if (hold) hold--;
    runs = hit ? runs + 1 : 0;
    if (hit && !hold && n < 12 && blk > 187 * 15) { hold = 190; fprintf(stderr, "[CHIRP] %d at %.3f s: %.0f Hz level %.3f\n", n, (double)blk * 256 / 48000.0, (k + 25) * 93.75, lev); ps3_jobring_dump(n++); }
}
/* local: SND_TRACE: listen for the crackle (short spikes right at block starts, several within a third of a second; same
 * test as _bench/spikes.py) and save the sound jobs behind it. SND_TRACE_MIN: how many spikes (default 4). At most 4 files. */
static __declspec(noinline) void crackle_watch(const float* st)
{
    extern int ps3_sndtrace_on(void); extern void ps3_sndtrace_dump(int);
    static int on = -1, need = 4, n; static unsigned long long at; static float d[512], tail[4]; static unsigned long long blk, hits[8], hold; static unsigned hn;
    if (on < 0) { on = ps3_sndtrace_on(); const char* e = getenv("SND_TRACE_MIN"); if (e && atoi(e) > 0 && atoi(e) <= 8) need = atoi(e); e = getenv("SND_TRACE_AT"); if (e) at = (unsigned long long)(atof(e) * 187.5); }
    if (!on) return;
    if (at && blk == at) { fprintf(stderr, "[CRACKLE] SND_TRACE_AT: %d\n", n); ps3_sndtrace_dump(n++); }
    blk++; memmove(d, d + 256, 256 * sizeof(float));   /* d: bend (second difference, larger channel) of the last block and this one */
    for (int i = 0; i < 256; i++) { float m = 0; for (int c = 0; c < 2; c++) { const float a = i > 1 ? st[2 * (i - 2) + c] : tail[2 * i + c], b = i > 0 ? st[2 * (i - 1) + c] : tail[2 + c], v = fabsf(st[2 * i + c] - 2 * b + a); if (v > m) m = v; } d[256 + i] = m; }
    memcpy(tail, st + 2 * 254, sizeof tail);
    const float h = fmaxf(d[256], fmaxf(d[257], d[258])); if (h < .02f || blk < 187 * 15) return;
    float t[3] = { 0, 0, 0 }, u[3] = { 0, 0, 0 };      /* third largest of 80 = 97th percentile */
    for (int i = 0; i < 80; i++) { float a = d[176 + i], b = d[268 + i]; for (int k = 0; k < 3; k++) { if (a > t[k]) { const float x = t[k]; t[k] = a; a = x; } if (b > u[k]) { const float x = u[k]; u[k] = b; b = x; } } }
    if (h <= 5 * fmaxf(t[2], u[2]) + .01f) return;
    hits[hn++ & 7] = blk;
    if (hn >= (unsigned)need && blk - hits[(hn - (unsigned)need) & 7] < 64 && blk >= hold && n < 4) { hold = blk + 187 * 20; fprintf(stderr, "[CRACKLE] %d at %.2f s of the recording\n", n, (double)blk * 256 / 48000.0); ps3_sndtrace_dump(n++); }
}
static unsigned s_batch[8];   /* the game's sound driver asks for the tag of the current block once per pass: how far it moved since the last pass */
static __declspec(noinline) void audio_batch_note(u64 blk, u64 nblk)
{
    static u64 was; const u64 d = (blk + nblk - was) % nblk; was = blk;
    s_batch[d > 6 ? 6 : d]++;
}
static void audio_mix_loop_paced(void)
{
    const uint64_t blk_ns = (uint64_t)CELL_AUDIO_BLOCK_SAMPLES * 1000000000ull / CELL_AUDIO_SAMPLE_RATE;
    /* Blocks of latency to build before the device starts (jitter buffer).
     * v59: 3 -> 8 blocks (16 -> 43 ms). With the game at 15-20 fps the mixer thread is
     * sometimes held off the CPU for several ms; 3 blocks ran the device dry = stutter. */
    int prime = 8;
#ifdef _WIN32
    /* v59: this thread is the audio clock. TIME_CRITICAL + MMCSS "Pro Audio" so a busy
     * frame cannot delay it (it sleeps ~5 ms between blocks). AUDIO_PRIO=0 -> normal. */
    { const char* e = getenv("AUDIO_PRIO");
      if (!(e && *e == '0')) {
          SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
          HMODULE av = LoadLibraryA("avrt.dll");
          if (av) {
              typedef HANDLE (WINAPI *AvSetFn)(LPCSTR, LPDWORD);
              AvSetFn f = (AvSetFn)GetProcAddress(av, "AvSetMmThreadCharacteristicsA");
              DWORD idx = 0; if (f) f("Pro Audio", &idx);
          }
      } }
#endif
    { const char* e = getenv("AUDIO_PREPAD"); if (e) prime = atoi(e); }
    int primed = 0;
    uint64_t late_t0 = 0;
    long elastic_us = 6000;
    { const char* e = getenv("AUDIO_ELASTIC_US"); if (e) elastic_us = atol(e); }
    uint64_t next = audio_now_ns();
    unsigned long long n_blocks = 0, n_silent = 0, n_skips = 0;
    uint64_t stat_t0 = next;
    printf("[cellAudio] Mixing thread started (clock-paced, fifo prime=%d)\n", prime);
    /* v139 eager consumption (ABX 0x20; AUDIO_AHEAD_BLOCKS, default 14 = 75 ms of total queued audio): play137/138 [audio-ring] maps
     * show the game's mixer writing in BURSTS -- 0..8 blocks ahead of the read index, i.e. it fills the whole
     * 8-block port ring and then stalls for tens of ms; a stall longer than its lead plays as holes. While the
     * host FIFO holds fewer than AUDIO_AHEAD_BLOCKS blocks, a block that is already written is consumed (and
     * the read index advanced, event sent) at once instead of at its clock tick (bounded by the total queued
     * audio, FIFO + device), so the game runs further ahead and the queue rides out its stalls (normally 3-6
     * blocks are queued; the extra ~8-10 blocks = ~50 ms more stall tolerance, and that much more latency). */
    long ahead_blocks = 16;   /* TOTAL queued audio (host FIFO + device) the eager mode may build, in blocks (75 ms) */
    { const char* e = getenv("AUDIO_AHEAD_BLOCKS"); if (e) ahead_blocks = atol(e); if (ahead_blocks < 0) ahead_blocks = 0; if (ahead_blocks > 40) ahead_blocks = 40; }   /* v148: cap 20 -> 40 (FIFO now 64) */
    /* v148 AUDIO_STRETCH thresholds (blocks of FIFO + device queue): start below LO, full AUDIO_STRETCH_MAX at MIN */
    long st_lo = ahead_blocks ? ahead_blocks * 3 / 4 : 12, st_mn = 3;
    { const char* e = getenv("AUDIO_STRETCH_LO_BLOCKS"); if (e) st_lo = atol(e); }
    { const char* e = getenv("AUDIO_STRETCH_MIN_BLOCKS"); if (e) st_mn = atol(e); }
    if (st_mn < 0) st_mn = 0;
    if (st_lo <= st_mn) st_lo = st_mn + 1;
    fprintf(stderr, "[audio] v148 stretch %s: max %.2fx, starts below %ld blocks, full at %ld; ahead %ld blocks; +%d frames lookahead\n",
            audio_stretch_on() ? "ON" : "off", audio_stretch_max(), st_lo, st_mn, ahead_blocks, ST_HS + ST_OV);
    unsigned long long n_eager = 0;
    /* AUDIO_EVEN (default 1; 0 = off): even steps for the eager mode. The game's sound engine plans as many blocks in
     * one go as the read index moved since its last pass. Eating every finished block at once moved it 2..8 blocks at a
     * time, so key-ons (read once per pass) came up to 5 blocks after pitch and volume (read live by the mixer): a voice
     * taken over from a silent sound played that old sound at the new volume for 10-25 ms = the "chirp". */
    int even = 1; uint64_t last_cons = 0;
    { const char* e = getenv("AUDIO_EVEN"); if (e) even = atoi(e); }
    while (s_mix_thread_running) {
        uint64_t now = audio_now_ns();
        int eager = 0;
        if (now < next) {
            extern volatile int g_abx;
            int dq = primed ? audio_backend_queued() : -1;
            long queued = (long)(s_fifo_w - s_fifo_r) * CELL_AUDIO_BLOCK_SAMPLES + (dq > 0 ? dq : 0);
            const uint64_t gap = !even || queued < ahead_blocks * CELL_AUDIO_BLOCK_SAMPLES / 4 ? 0
                               : queued < ahead_blocks * CELL_AUDIO_BLOCK_SAMPLES / 2 ? 2000000ull : 3600000ull;
            if (primed && ahead_blocks && (g_abx & 0x20) && dq >= 0 && queued < ahead_blocks * CELL_AUDIO_BLOCK_SAMPLES && now - last_cons >= gap && audio_ports_ready()) {
                eager = 1; n_eager++;
            } else {
                if (primed) audio_feed_device(1);
                audio_sleep_short(next - now);
                continue;
            }
        }
        if (!eager && now - next > (uint64_t)AUDIO_MAX_CATCHUP_MS * 1000000ull) { next = now; n_skips++; late_t0 = 0; }

        /* v60: wait (bounded) for a late guest block instead of playing a hole. */
        if (elastic_us && primed && !eager) {
            int q = audio_backend_queued();
            long slack = (long)(s_fifo_w - s_fifo_r) * CELL_AUDIO_BLOCK_SAMPLES + (q > 0 ? q : 0);
            if (slack >= 2 * CELL_AUDIO_BLOCK_SAMPLES && audio_ports_late()) {
                if (!late_t0) late_t0 = now;
                if (now - late_t0 < (uint64_t)elastic_us * 1000ull) {
                    audio_feed_device(1);
#ifdef _WIN32
                    Sleep(1);
#else
                    usleep(250);
#endif
                    continue;
                }
            }
            if (late_t0) { s_n_late_waits++; s_late_wait_us += (now - late_t0) / 1000; late_t0 = 0; }
        }

        { const unsigned long long g0 = s_n_late_gaps;
          audio_mix_one_block();
          /* v144: the 3rd hole in a row -> dump every guest PPU thread's current call (FREEZE_DUMP=1) */
          static int s_run = 0;
          if (s_n_late_gaps != g0) { if (++s_run == 3) { extern void ps3_freeze_dump_now(const char*); ps3_freeze_dump_now("audio holes"); } }
          else s_run = 0; }
        n_blocks++; last_cons = now;
        { int nz = 0; for (u32 i = 0; i < CELL_AUDIO_BLOCK_SAMPLES * 2; i += 4) if (s_mix_buffer[i] != 0.0f) { nz = 1; break; }
          if (!nz) n_silent++; }
        { static int _ap = -1; if (_ap < 0) _ap = getenv("AUDIO_PEAK") ? 1 : 0;
          if (_ap) { static unsigned _n = 0; float pk = 0.0f;
            for (u32 i = 0; i < CELL_AUDIO_BLOCK_SAMPLES * 2; i++) {
                float a = s_mix_buffer[i]; if (a < 0) a = -a; if (a > pk) pk = a; }
            if ((++_n % 200) == 0 || (pk > 0.001f && _n < 40))
                fprintf(stderr, "[audio-peak] block#%u peak=%.4f\n", _n, pk); } }
        { static FILE* _wf = (FILE*)-1;
          if (_wf == (FILE*)-1) { const char* e = getenv("AUDIO_WAV"); _wf = e ? fopen(e, "wb") : NULL; }
          chirp_watch(s_mix_buffer); crackle_watch(s_mix_buffer);
          if (_wf) { fwrite(s_mix_buffer, sizeof(float), CELL_AUDIO_BLOCK_SAMPLES * 2, _wf);
                     extern volatile unsigned long long g_audio_wav_blk; g_audio_wav_blk++; } }   /* v249: F7 marks log it */
#ifdef _WIN32
        /* local: AUDIO_WAV recordings: F2 in the game window writes the position down */
          if (g_audio_wav_blk) { static int was; const int dn = (GetAsyncKeyState(0x71) & 0x8000) != 0;
            if (dn && !was) { HWND fg = GetForegroundWindow(); DWORD pid = 0; if (fg) GetWindowThreadProcessId(fg, &pid);
              if (pid == GetCurrentProcessId()) fprintf(stderr, "[audio-mark] F2 at %.2f s of the recording\n", (double)g_audio_wav_blk * CELL_AUDIO_BLOCK_SAMPLES / 48000.0); }
            was = dn; }
#endif

        /* Into the FIFO. If the device runs slower than our clock the FIFO grows;
         * past 12 blocks (64 ms) drop the oldest block (rare: clock drift). */
        if (audio_stretch_on()) {            /* v148 */
            const int dq = primed ? audio_backend_queued() : 0;
            const long qf = (long)(s_fifo_w - s_fifo_r) * CELL_AUDIO_BLOCK_SAMPLES + (dq > 0 ? dq : 0);
            audio_stretch_push(s_mix_buffer, qf, st_lo * (long)CELL_AUDIO_BLOCK_SAMPLES, st_mn * (long)CELL_AUDIO_BLOCK_SAMPLES, primed);
        } else audio_fifo_push(s_mix_buffer);
        if (!primed && s_fifo_w - s_fifo_r >= (unsigned)prime) primed = 1;
        if (primed) audio_feed_device(1);

        audio_notify_event_queues();
        next += blk_ns;

        { static int on = -1; if (on < 0) on = getenv("AUDIO_RATE") ? 1 : 0;
          if (on && now - stat_t0 >= 5000000000ull) {
              double sec = (double)(now - stat_t0) / 1e9;
              extern volatile int g_abx;   /* v132 */
              fprintf(stderr, "[audio-rate] %.1f blocks/s (187.5 = real time), silent %.1f%%, "
                      "device underrun pads %llu, drift drops %llu, clock skips %llu, fifo %u, device queued %d, "
                      "late guest blocks waited %llu (%llu ms), late holes played %llu (concealed %llu, fade-ins %llu, stalled %llu, give-ups %llu, sentinel %d), eager %llu (abx 0x%02X)\n",
                      n_blocks / sec, n_blocks ? 100.0 * n_silent / n_blocks : 0.0,
                      s_n_pads, s_n_drops, n_skips, s_fifo_w - s_fifo_r, audio_backend_queued(),
                      s_n_late_waits, s_late_wait_us / 1000, s_n_late_gaps, s_n_plc_conceal, s_n_plc_fadein, s_n_stall, s_n_stall_giveup, s_sent, n_eager, g_abx);
              fprintf(stderr, "[audio-clip] v249 clipped samples %llu in %llu blocks (%.1f%% of blocks), mix peak %.2f before the clamp, port peaks %.2f %.2f, limiter: %llu blocks, lowest volume %.2f%c",
                      s_n_clip, s_n_clip_blk, n_blocks ? 100.0 * s_n_clip_blk / n_blocks : 0.0, s_clip_peak, s_port_peak[0], s_port_peak[1], s_n_lim_blk, s_lim_low, 10);
              fprintf(stderr, "[audio-batch] blocks the game planned per pass: 0:%u 1:%u 2:%u 3:%u 4:%u 5:%u 6+:%u (even %d)%c",
                      s_batch[0], s_batch[1], s_batch[2], s_batch[3], s_batch[4], s_batch[5], s_batch[6], even, 10);
              memset(s_batch, 0, sizeof s_batch);
              s_n_clip = s_n_clip_blk = s_n_lim_blk = 0; s_clip_peak = 0; s_lim_low = 1.0f; for (int q = 0; q < CELL_AUDIO_PORT_MAX; q++) s_port_peak[q] = 0;
              if (audio_stretch_on())
                  fprintf(stderr, "[audio-stretch] %llu steps, %llu stretched, +%.0f ms added, avg r %.3f, max r %.2f\n",
                          s_st_steps, s_st_sx_steps, s_st_added * 1000.0 / CELL_AUDIO_SAMPLE_RATE,
                          s_st_steps ? s_st_rsum / (double)s_st_steps : 1.0, s_st_rmax);
              s_st_steps = s_st_sx_steps = s_st_added = 0; s_st_rsum = 0; s_st_rmax = 0;
              n_blocks = n_silent = n_skips = 0; s_n_pads = s_n_drops = 0; stat_t0 = now;
              s_n_late_waits = s_late_wait_us = s_n_late_gaps = 0; s_n_plc_conceal = s_n_plc_fadein = 0; s_n_stall = s_n_stall_giveup = 0; n_eager = 0;
          } }
    }
    printf("[cellAudio] Mixing thread stopped\n");
}

static int audio_pace_enabled(void)
{
    static int v = -1;
    if (v < 0) { const char* e = getenv("AUDIO_PACE"); v = (e && *e == '0') ? 0 : 1; }
    return v;
}

#ifdef _WIN32
static unsigned __stdcall audio_mix_thread_func(void* arg)
{
    (void)arg;
    printf("[cellAudio] Mixing thread started\n");
    if (audio_pace_enabled()) { audio_mix_loop_paced(); return 0; }

    /* Pace to the device clock. The PS3 consumes one block every 5.33 ms;
     * the old Sleep(2)/Sleep(5) loop keyed on a queue depth the 1056-frame
     * WASAPI buffer can never reach, so it mixed ~225 blocks/s and the device
     * dropped the surplus: 20% of the audio thrown away, and a guest mixer
     * (GH3's FMOD) that could not keep ahead of the read index played gaps.
     * With no device, pace on the performance counter instead. */
    LARGE_INTEGER qf, q0; QueryPerformanceFrequency(&qf); QueryPerformanceCounter(&q0);
    unsigned long long blocks = 0;
    while (s_mix_thread_running) {
        const int room = audio_backend_room();
        if (room >= 0 && room < CELL_AUDIO_BLOCK_SAMPLES) { audio_backend_wait(); continue; }
        if (room < 0) {
            LARGE_INTEGER now; QueryPerformanceCounter(&now);
            const long long due = q0.QuadPart +
                (long long)(blocks * CELL_AUDIO_BLOCK_SAMPLES * qf.QuadPart / CELL_AUDIO_SAMPLE_RATE);
            if (now.QuadPart < due) { Sleep(1); continue; }
            /* More than 50 ms behind (device just went away, a debugger
             * stop): drop the backlog instead of mixing it in a burst. */
            if (now.QuadPart - due > qf.QuadPart / 20)
                q0.QuadPart = now.QuadPart -
                    (long long)(blocks * CELL_AUDIO_BLOCK_SAMPLES * qf.QuadPart / CELL_AUDIO_SAMPLE_RATE);
        }
        blocks++;
        /* Mix and submit one block */
        audio_mix_one_block();
        /* AUDIO_PEAK=1: report the mixed block's peak amplitude periodically so
         * "is any port producing sound" is answerable (LBP Bink movie audio). */
        { static int _ap = -1; if (_ap < 0) _ap = getenv("AUDIO_PEAK") ? 1 : 0;
          if (_ap) { static unsigned _n = 0; float pk = 0.0f;
            for (u32 i = 0; i < CELL_AUDIO_BLOCK_SAMPLES * 2; i++) {
                float a = s_mix_buffer[i]; if (a < 0) a = -a; if (a > pk) pk = a; }
            if ((++_n % 200) == 0 || (pk > 0.001f && _n < 40))
                fprintf(stderr, "[audio-peak] block#%u peak=%.4f\n", _n, pk); } }
        /* AUDIO_WAV=<file>: append the final mix as raw f32le stereo 48 kHz
         * (ffmpeg -f f32le -ar 48000 -ac 2 -i <file>). */
        { static FILE* _wf = (FILE*)-1;
          if (_wf == (FILE*)-1) { const char* e = getenv("AUDIO_WAV"); _wf = e ? fopen(e, "wb") : NULL; }
          if (_wf) fwrite(s_mix_buffer, sizeof(float), CELL_AUDIO_BLOCK_SAMPLES * 2, _wf); }
        audio_backend_submit(s_mix_buffer, CELL_AUDIO_BLOCK_SAMPLES);
        /* AUDIO_RATE=1: blocks mixed vs real time, and frames dropped. */
        { static int on = -1; if (on < 0) on = getenv("AUDIO_RATE") ? 1 : 0;
          if (on) { static ULONGLONG t0; static unsigned n, z; static unsigned long long d0;
            ULONGLONG now = GetTickCount64(); if (!t0) t0 = now; n++;
            { int nz = 0; for (u32 i = 0; i < CELL_AUDIO_BLOCK_SAMPLES * 2; i++) if (s_mix_buffer[i] != 0.0f) { nz = 1; break; }
              if (!nz) z++; }
            if (now - t0 >= 5000) {
                fprintf(stderr, "[audio-rate] %.1f blocks/s (real time 187.5), silent %.1f%%, dropped %.0f frames/s, device buf %u%c",
                        n * 1000.0 / (now - t0), n ? 100.0 * z / n : 0.0, (g_audio_dropped - d0) * 1000.0 / (now - t0),
                #if AUDIO_BACKEND_WASAPI
                        (unsigned)s_wasapi_buf_frames, 10);
#else
                        0u, 10);
#endif
                n = z = 0; d0 = g_audio_dropped; t0 = now; } } }

        /* Notify event queues */
        audio_notify_event_queues();
    }

    printf("[cellAudio] Mixing thread stopped\n");
    return 0;
}
#else
static void* audio_mix_thread_func(void* arg)
{
    (void)arg;
    printf("[cellAudio] Mixing thread started\n");
    if (audio_pace_enabled()) { audio_mix_loop_paced(); return NULL; }

    while (s_mix_thread_running) {
        audio_mix_one_block();
        audio_backend_submit(s_mix_buffer, CELL_AUDIO_BLOCK_SAMPLES);
        audio_notify_event_queues();

        u32 queued = audio_backend_queued_samples();
        if (queued > CELL_AUDIO_BLOCK_SAMPLES * 4) {
            usleep(5000);
        } else {
            usleep(2000);
        }
    }

    printf("[cellAudio] Mixing thread stopped\n");
    return NULL;
}
#endif

static int audio_start_mix_thread(void)
{
    s_mix_thread_running = 1;

#ifdef _WIN32
    s_mix_thread = (HANDLE)_beginthreadex(NULL, 0, audio_mix_thread_func,
                                           NULL, 0, NULL);
    if (!s_mix_thread) {
        s_mix_thread_running = 0;
        return -1;
    }
#else
    if (pthread_create(&s_mix_thread, NULL, audio_mix_thread_func, NULL) != 0) {
        s_mix_thread_running = 0;
        return -1;
    }
    s_mix_thread_live = 1;
#endif
    return 0;
}

static void audio_stop_mix_thread(void)
{
    s_mix_thread_running = 0;
#ifdef _WIN32
    if (s_mix_thread) {
        WaitForSingleObject(s_mix_thread, 2000);
        CloseHandle(s_mix_thread);
        s_mix_thread = NULL;
    }
#else
    /* Same guard. Init leaves s_audio_initialized set even when the mixing
     * thread failed to start ("continuing silently" -- a title without audio
     * still runs), so Quit reaches here with s_mix_thread never assigned.
     * pthread_t has no null value to test, and joining an unset one, or
     * joining the same one twice, is undefined rather than an error the way
     * WaitForSingleObject on a null HANDLE is. */
    if (s_mix_thread_live) {
        pthread_join(s_mix_thread, NULL);
        s_mix_thread_live = 0;
    }
#endif
}

/* ---------------------------------------------------------------------------
 * API implementations
 * -----------------------------------------------------------------------*/

s32 cellAudioInit(void)
{
    /* PS3_NO_AUDIO=1: report that the audio library is unavailable. Middleware
     * that drives its mixer through SPU jobs will otherwise block the whole boot
     * waiting on work we cannot yet complete; failing here lets a title take its
     * silent path and keep going. Diagnostic first, workaround second. */
    if (getenv("PS3_NO_AUDIO")) {
        printf("[cellAudio] PS3_NO_AUDIO -- reporting audio unavailable\n");
        return (s32)CELL_AUDIO_ERROR_NOT_INIT;
    }
    printf("[cellAudio] Init()\n");

    if (s_audio_initialized)
        return CELL_AUDIO_ERROR_ALREADY_INIT;

    memset(s_ports, 0, sizeof(s_ports));
    memset(s_notify_queues, 0, sizeof(s_notify_queues));
    mutex_init(&s_audio_mutex);

    if (audio_backend_init() < 0) {
        fprintf(stderr, "[cellAudio] WARNING: Audio backend init failed, continuing silently\n");
        /* Don't fail -- games should still run without audio */
    }


#ifdef _WIN32
    { LARGE_INTEGER f, c;
      QueryPerformanceFrequency(&f); QueryPerformanceCounter(&c);
      s_audio_start_us = (u64)(c.QuadPart / f.QuadPart) * 1000000ULL +
          (u64)(c.QuadPart % f.QuadPart) * 1000000ULL / (u64)f.QuadPart; }
#else
    { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
      s_audio_start_us = (u64)ts.tv_sec * 1000000ULL + (u64)ts.tv_nsec / 1000ULL; }
#endif
    if (audio_start_mix_thread() < 0) {
        printf("[cellAudio] WARNING: Could not start mixing thread\n");
    }

    s_audio_initialized = 1;
    return CELL_OK;
}

s32 cellAudioQuit(void)
{
    printf("[cellAudio] Quit()\n");

    if (!s_audio_initialized)
        return CELL_AUDIO_ERROR_NOT_INIT;

    audio_stop_mix_thread();
    audio_backend_shutdown();

    /* Port buffers live in the guest vm_base arena (bump-allocated, not host
     * malloc) -- just drop the references; never free() them. */
    for (int i = 0; i < CELL_AUDIO_PORT_MAX; i++) {
        s_ports[i].buffer = NULL;
        s_ports[i].in_use = 0;
        s_ports[i].running = 0;
    }

    mutex_destroy(&s_audio_mutex);
    s_audio_initialized = 0;
    return CELL_OK;
}

s32 cellAudioPortOpen(const CellAudioPortParam* param, u32* portNum)
{
    if (!s_audio_initialized)
        return CELL_AUDIO_ERROR_NOT_INIT;

    /* param / portNum are GUEST addresses; translate, and read the BE u64 param
     * fields via vm_read64 (a raw param->nChannel faults / is host-endian). */
    uint32_t param_ea   = (uint32_t)(uintptr_t)param;
    uint32_t portNum_ea = (uint32_t)(uintptr_t)portNum;
    if (!param_ea || !portNum_ea)
        return CELL_AUDIO_ERROR_PARAM;

    u64 nch  = vm_read64(param_ea + 0);   /* nChannel */
    u64 nblk = vm_read64(param_ea + 8);   /* nBlock   */
    printf("[cellAudio] PortOpen(nChannel=%llu, nBlock=%llu)\n",
           (unsigned long long)nch, (unsigned long long)nblk);

    if (nch != CELL_AUDIO_PORT_2CH && nch != CELL_AUDIO_PORT_8CH)
        return CELL_AUDIO_ERROR_PARAM;
    if (nblk != CELL_AUDIO_BLOCK_8 && nblk != CELL_AUDIO_BLOCK_16 && nblk != CELL_AUDIO_BLOCK_32)
        return CELL_AUDIO_ERROR_PARAM;

    mutex_lock(&s_audio_mutex);

    /* Find a free port slot */
    s32 found = -1;
    for (u32 i = 0; i < CELL_AUDIO_PORT_MAX; i++) {
        if (!s_ports[i].in_use) {
            found = (s32)i;
            break;
        }
    }

    if (found < 0) {
        mutex_unlock(&s_audio_mutex);
        return CELL_AUDIO_ERROR_PORT_FULL;
    }

    AudioPortSlot* port = &s_ports[found];
    port->in_use  = 1;
    port->running = 0;
    /* Store the decoded (host-endian) param values, not the raw BE guest bytes. */
    memset(&port->param, 0, sizeof(port->param));
    port->param.nChannel = nch;
    port->param.nBlock   = nblk;
    port->read_index  = 0;
    port->write_index = 0;

    /* Allocate the audio buffer in GUEST memory so portAddr/readIndexAddr are
     * real guest addresses (the game's mixer -- FMOD here -- writes PCM there
     * and validates them as 1 MB-aligned guest pointers; a host pointer trips
     * its "invalid parameter" check). Bump from a free main-memory window; the
     * host-side `buffer` is just the vm_base view of the same bytes. */
    u32 buf_samples = (u32)(nblk * CELL_AUDIO_BLOCK_SAMPLES * nch);
    port->buf_size = buf_samples * (u32)sizeof(float);

    /* Keep audio outside sys_memory (0x40000000..0x50000000), the HLE heap
     * (0x50000000..0x58000000), and sys_vm (0x60000000..0x70000000).
     * Reserve two 1-MB pages per port so reopening reuses its own storage. */
    u32 guest_buf = 0x58000000u + (u32)found * 0x200000u;
    u32 guest_ridx = guest_buf + 0x100000u;
    if (vm_commit(guest_buf, 0x200000u) != CELL_OK) {
        port->in_use = 0;
        mutex_unlock(&s_audio_mutex);
        return CELL_AUDIO_ERROR_AUDIOSYSTEM;
    }

    port->buffer = (float*)(vm_base + guest_buf);     /* host view of guest buffer */
    memset(port->buffer, 0, port->buf_size);
    vm_write64(guest_ridx, 0);                        /* read index counter (u64, see below) */

    port->port_addr     = guest_buf;
    port->read_idx_addr = guest_ridx;

    vm_write32(portNum_ea, (u32)found);   /* guest out-param */

    mutex_unlock(&s_audio_mutex);
    return CELL_OK;
}

s32 cellAudioPortClose(u32 portNum)
{
    printf("[cellAudio] PortClose(port=%u)\n", portNum);

    if (!s_audio_initialized)
        return CELL_AUDIO_ERROR_NOT_INIT;

    if (portNum >= CELL_AUDIO_PORT_MAX)
        return CELL_AUDIO_ERROR_PORT_NOT_OPEN;

    mutex_lock(&s_audio_mutex);

    if (!s_ports[portNum].in_use) {
        mutex_unlock(&s_audio_mutex);
        return CELL_AUDIO_ERROR_PORT_NOT_OPEN;
    }

    /* buffer points INTO the guest vm_base arena (reserved per port in PortOpen),
     * not a host malloc -- do NOT free() it (that corrupts the host heap).
     * The guest window is reclaimed wholesale when vm_base is released. */
    s_ports[portNum].buffer = NULL;

    s_ports[portNum].in_use  = 0;
    s_ports[portNum].running = 0;

    mutex_unlock(&s_audio_mutex);
    return CELL_OK;
}

s32 cellAudioPortStart(u32 portNum)
{
    printf("[cellAudio] PortStart(port=%u)\n", portNum);

    if (!s_audio_initialized)
        return CELL_AUDIO_ERROR_NOT_INIT;

    if (portNum >= CELL_AUDIO_PORT_MAX || !s_ports[portNum].in_use)
        return CELL_AUDIO_ERROR_PORT_NOT_OPEN;

    if (s_ports[portNum].running)
        return CELL_AUDIO_ERROR_PORT_ALREADY_RUN;

    mutex_lock(&s_audio_mutex);
    s_ports[portNum].running = 1;
    mutex_unlock(&s_audio_mutex);

    return CELL_OK;
}

s32 cellAudioPortStop(u32 portNum)
{
    printf("[cellAudio] PortStop(port=%u)\n", portNum);

    if (!s_audio_initialized)
        return CELL_AUDIO_ERROR_NOT_INIT;

    if (portNum >= CELL_AUDIO_PORT_MAX || !s_ports[portNum].in_use)
        return CELL_AUDIO_ERROR_PORT_NOT_OPEN;

    if (!s_ports[portNum].running)
        return CELL_AUDIO_ERROR_PORT_NOT_RUN;

    mutex_lock(&s_audio_mutex);
    s_ports[portNum].running = 0;
    mutex_unlock(&s_audio_mutex);

    return CELL_OK;
}

s32 cellAudioGetPortBlockTag(u32 portNum, u64 blockNo, u64* tag)
{
    uint32_t tag_ea = (uint32_t)(uintptr_t)tag;
    if (!s_audio_initialized)
        return CELL_AUDIO_ERROR_NOT_INIT;
    if (portNum >= CELL_AUDIO_PORT_MAX)
        return CELL_AUDIO_ERROR_PARAM;
    if (!s_ports[portNum].in_use)
        return CELL_AUDIO_ERROR_PORT_NOT_OPEN;
    if (!tag_ea)
        return CELL_AUDIO_ERROR_PARAM;

    mutex_lock(&s_audio_mutex);
    AudioPortSlot* port = &s_ports[portNum];
    u64 nblk = port->param.nBlock ? port->param.nBlock : 1;
    if (blockNo >= nblk) {
        mutex_unlock(&s_audio_mutex);
        return CELL_AUDIO_ERROR_PARAM;
    }
    audio_batch_note(blockNo, nblk);
    u64 t = port->read_index + blockNo - (port->read_index % nblk);
    if (blockNo < port->read_index % nblk) t += nblk;
    mutex_unlock(&s_audio_mutex);

    vm_write64(tag_ea, t);
    return CELL_OK;
}

s32 cellAudioGetPortTimestamp(u32 portNum, u64 tag, u64* stamp)
{
    uint32_t stamp_ea = (uint32_t)(uintptr_t)stamp;
    if (!s_audio_initialized)
        return CELL_AUDIO_ERROR_NOT_INIT;
    if (portNum >= CELL_AUDIO_PORT_MAX)
        return CELL_AUDIO_ERROR_PARAM;
    if (!s_ports[portNum].in_use)
        return CELL_AUDIO_ERROR_PORT_NOT_OPEN;
    if (!stamp_ea)
        return CELL_AUDIO_ERROR_PARAM;

    mutex_lock(&s_audio_mutex);
    u64 global_counter = s_ports[portNum].read_index;
    mutex_unlock(&s_audio_mutex);
    if (tag > global_counter)
        return CELL_AUDIO_ERROR_TAG_NOT_FOUND;

    u64 t = s_audio_start_us + tag * 256000000ULL / 48000ULL;
    vm_write64(stamp_ea, t);
    return CELL_OK;
}

/* cellAudioCreateNotifyEventQueue(sys_event_queue_t* id, u64* key)
 *
 * Creates the queue the game will block on for audio-period events, and
 * registers it for notification in one step -- the game never calls
 * SetNotifyEventQueue for this one.
 *
 * This was missing entirely. YDKJ imports it, got the unimplemented-NID path,
 * and then blocked on an id nothing had created: sys_event_queue_receive
 * answered CELL_ESRCH every time and the title logged 1.7 MILLION
 * "ERROR - LIBAUDIO DROPOUT" lines in a 60 s run.
 *
 * Both params are GUEST addresses and both are big-endian out-values; the id
 * is 32-bit and the key 64-bit, so they cannot be written with a plain store. */
s32 cellAudioCreateNotifyEventQueue(u32* id, u64* key)
{
    uint32_t id_ea  = (uint32_t)(uintptr_t)id;
    uint32_t key_ea = (uint32_t)(uintptr_t)key;

    printf("[cellAudio] CreateNotifyEventQueue(id_ea=0x%08X key_ea=0x%08X)\n",
           id_ea, key_ea);

    if (!s_audio_initialized)
        return CELL_AUDIO_ERROR_NOT_INIT;
    if (!id_ea || !key_ea)
        return CELL_AUDIO_ERROR_PARAM;

    /* A distinct key per queue: the notify path resolves queues BY KEY, and the
     * game creates its other queues with key 0, so reusing 0 here would make
     * find_queue_by_key ambiguous and post audio events to whichever matched. */
    static uint64_t s_next_key = 0x8000000000000001ull;
    uint64_t k = s_next_key++;

    uint32_t qid = sys_event_queue_create_direct(k, 8);
    if (!qid)
        return CELL_AUDIO_ERROR_EVENT_QUEUE;

    mutex_lock(&s_audio_mutex);
    int slot = -1;
    for (int i = 0; i < CELL_AUDIO_MAX_NOTIFY_EVENT_QUEUES; i++) {
        if (!s_notify_queues[i].in_use) { slot = i; break; }
    }
    if (slot < 0) { mutex_unlock(&s_audio_mutex); return CELL_AUDIO_ERROR_PARAM; }
    s_notify_queues[slot].in_use = 1;
    s_notify_queues[slot].key    = k;
    mutex_unlock(&s_audio_mutex);

    vm_write32(id_ea, qid);
    vm_write64(key_ea, k);
    printf("[cellAudio] CreateNotifyEventQueue -> id=%u key=0x%llX\n",
           qid, (unsigned long long)k);
    return CELL_OK;
}

s32 cellAudioSetNotifyEventQueue(u64 key)
{
    printf("[cellAudio] SetNotifyEventQueue(key=0x%llX)\n",
           (unsigned long long)key);

    if (!s_audio_initialized)
        return CELL_AUDIO_ERROR_NOT_INIT;

    mutex_lock(&s_audio_mutex);

    for (int i = 0; i < CELL_AUDIO_MAX_NOTIFY_EVENT_QUEUES; i++) {
        if (!s_notify_queues[i].in_use) {
            s_notify_queues[i].in_use = 1;
            s_notify_queues[i].key = key;
            mutex_unlock(&s_audio_mutex);
            return CELL_OK;
        }
    }

    mutex_unlock(&s_audio_mutex);
    return CELL_AUDIO_ERROR_PARAM; /* no free slots */
}

s32 cellAudioRemoveNotifyEventQueue(u64 key)
{
    printf("[cellAudio] RemoveNotifyEventQueue(key=0x%llX)\n",
           (unsigned long long)key);

    if (!s_audio_initialized)
        return CELL_AUDIO_ERROR_NOT_INIT;

    mutex_lock(&s_audio_mutex);

    for (int i = 0; i < CELL_AUDIO_MAX_NOTIFY_EVENT_QUEUES; i++) {
        if (s_notify_queues[i].in_use && s_notify_queues[i].key == key) {
            s_notify_queues[i].in_use = 0;
            mutex_unlock(&s_audio_mutex);
            return CELL_OK;
        }
    }

    mutex_unlock(&s_audio_mutex);
    return CELL_AUDIO_ERROR_PARAM;
}

s32 cellAudioGetPortConfig(u32 portNum, CellAudioPortConfig* config)
{
    if (!s_audio_initialized)
        return CELL_AUDIO_ERROR_NOT_INIT;

    if (portNum >= CELL_AUDIO_PORT_MAX || !s_ports[portNum].in_use)
        return CELL_AUDIO_ERROR_PORT_NOT_OPEN;

    if (!config)
        return CELL_AUDIO_ERROR_PARAM;

    /* `config` is a GUEST address; write the BE struct field-by-field at its
     * guest offsets (8-byte aligned u64s). */
    uint32_t cfg = (uint32_t)(uintptr_t)config;
    if (!cfg)
        return CELL_AUDIO_ERROR_PARAM;

    mutex_lock(&s_audio_mutex);
    AudioPortSlot* port = &s_ports[portNum];

    /* CellAudioPortConfig (cell/audio.h). sys_addr_t is uintptr_t, which on the
     * 32-bit PPU ABI is FOUR bytes -- not eight. Writing the two sys_addr_t
     * fields as u64 shifted every field past it and left the game reading the
     * high (zero) half of readIndexAddr as its pointer:
     *   sys_addr_t readIndexAddr;  u32 @  0
     *   uint32_t   status;         u32 @  4
     *   uint64_t   nChannel;       u64 @  8
     *   uint64_t   nBlock;         u64 @ 16
     *   uint32_t   portSize;       u32 @ 24
     *   sys_addr_t portAddr;       u32 @ 28      -> 32 bytes */
    vm_write32(cfg +  0, (u32)port->read_idx_addr);                          /* readIndexAddr */
    vm_write32(cfg +  4, port->running ? CELL_AUDIO_STATUS_RUN
                                       : CELL_AUDIO_STATUS_READY);           /* status */
    vm_write64(cfg +  8, port->param.nChannel);                             /* nChannel */
    vm_write64(cfg + 16, port->param.nBlock);                               /* nBlock */
    vm_write32(cfg + 24, port->buf_size);                                   /* portSize */
    vm_write32(cfg + 28, (u32)port->port_addr);                             /* portAddr */

    { static int _n = 0; if ((_n < 24 && _n++ < 24))
        fprintf(stderr, "[cellAudio] GetPortConfig(port=%u) status=%s bufEA=0x%08X ridxEA=0x%08X\n",
                portNum, port->running ? "RUN" : "READY",
                (u32)port->port_addr, (u32)port->read_idx_addr); }

    mutex_unlock(&s_audio_mutex);
    return CELL_OK;
}

s32 cellAudioPortGetStatus(u32 portNum, u32* status)
{
    if (!s_audio_initialized)
        return CELL_AUDIO_ERROR_NOT_INIT;

    if (portNum >= CELL_AUDIO_PORT_MAX || !status)
        return CELL_AUDIO_ERROR_PARAM;

    if (!s_ports[portNum].in_use) {
        vm_write32((u32)(uintptr_t)status, CELL_AUDIO_STATUS_CLOSE);
    } else if (s_ports[portNum].running) {
        vm_write32((u32)(uintptr_t)status, CELL_AUDIO_STATUS_RUN);
    } else {
        vm_write32((u32)(uintptr_t)status, CELL_AUDIO_STATUS_READY);
    }

    return CELL_OK;
}

s32 cellAudioSetPersonalDevice(s32 iPersonalStream, s32 iDevice)
{
    (void)iPersonalStream;
    (void)iDevice;
    printf("[cellAudio] SetPersonalDevice(stream=%d, device=%d) - stub\n",
           iPersonalStream, iDevice);
    return CELL_OK;
}

s32 cellAudioUnsetPersonalDevice(s32 iPersonalStream)
{
    (void)iPersonalStream;
    printf("[cellAudio] UnsetPersonalDevice(stream=%d) - stub\n", iPersonalStream);
    return CELL_OK;
}
