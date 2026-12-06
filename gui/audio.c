/* Sounds, synthesised: a relay's armature hitting its stop, a typewriter
 * key. No sample files. Without an audio device, everything is silent. */
#include <math.h>
#include <stdlib.h>

#include "gui_internal.h"

#define RATE 44100

struct Audio {
    SDL_AudioStream *stream;
    uint32_t noise; /* xorshift state */
};

Audio *audio_open(void)
{
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO))
        return NULL;
    Audio *a = calloc(1, sizeof *a);
    if (!a)
        return NULL;
    SDL_AudioSpec spec = {SDL_AUDIO_F32, 1, RATE};
    a->stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL);
    if (!a->stream) {
        free(a);
        return NULL;
    }
    SDL_ResumeAudioStreamDevice(a->stream);
    a->noise = 0x9E3779B9u;
    return a;
}

void audio_close(Audio *a)
{
    if (!a)
        return;
    SDL_DestroyAudioStream(a->stream);
    free(a);
}

static float noise(Audio *a)
{
    a->noise ^= a->noise << 13;
    a->noise ^= a->noise >> 17;
    a->noise ^= a->noise << 5;
    return (float)(a->noise & 0xFFFF) / 32768.0f - 1.0f;
}

/* A click: a burst of noise and a short metallic ring, decaying fast. */
static void click(Audio *a, float volume, float ring_hz, float decay_ms)
{
    if (!a)
        return;
    enum { N = RATE * 40 / 1000 }; /* 40 ms */
    float buf[N];
    float k = 1000.0f / (decay_ms * (float)RATE);
    for (int i = 0; i < N; i++) {
        float t = (float)i;
        float env = expf(-t * k * 6.9f);
        float ring = sinf(6.2831853f * ring_hz * t / (float)RATE);
        buf[i] = volume * env * (0.7f * noise(a) + 0.5f * ring);
    }
    /* Don't let clicks pile up if the device lags behind. */
    if (SDL_GetAudioStreamQueued(a->stream) < (int)(sizeof buf * 4))
        SDL_PutAudioStreamData(a->stream, buf, (int)sizeof buf);
}

void audio_relay(Audio *a, bool pull_in)
{
    if (pull_in)
        click(a, 0.45f, 2300.0f, 9.0f);
    else
        click(a, 0.25f, 3100.0f, 6.0f);
}

void audio_typewriter(Audio *a)
{
    click(a, 0.35f, 900.0f, 14.0f);
}
