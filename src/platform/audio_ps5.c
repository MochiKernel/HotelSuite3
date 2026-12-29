/* The waveOut calls that nnaudio.c plays the game's sound with, on ps5-kit's one 48 kHz stereo output. Follows Affogato's
   plat_audio_sdl.c, which does the same on SDL: a block of samples is done once the output has taken all of it. */
#include <windows.h>
#include <mmsystem.h>
#include <pthread.h>
#include <stdbool.h>

typedef void (*fill_fn)(int16_t *frames, int count, void *user);
bool audio_start(fill_fn fill, void *user);                                     /* ps5-kit's platform.c */

enum { STREAMS = 8, BLOCKS = 256, WRONG_FORMAT = 32, NO_ROOM = 7 };
struct stream {
    int open, playing, volume;                                                  /* 0 .. 0xffff */
    HANDLE event;
    WAVEHDR *block[BLOCKS];
    unsigned head, tail, offset;                                                /* blocks played, blocks given, bytes of `head` played */
    uint64_t frames;
};
static struct stream streams[STREAMS];
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

/* On the output's own thread. The streams (the sound, a movie's) are added up. */
static void fill(int16_t *out, int count, void *unused) {
    (void)unused;
    int32_t sum[256 * 2] = {0};
    HANDLE tell[STREAMS];
    int told = 0;
    if (count > 256) count = 256;
    pthread_mutex_lock(&lock);
    for (int i = 0; i < STREAMS; i++) {
        struct stream *s = &streams[i];
        int done = 0;
        for (int at = 0; s->open && s->playing && at < count && s->head != s->tail;) {
            WAVEHDR *b = s->block[s->head % BLOCKS];
            const int16_t *from = (const int16_t *)(b->lpData + s->offset);
            int n = (int)((b->dwBufferLength - s->offset) / 4);
            if (n > count - at) n = count - at;
            for (int k = 0; k < n * 2; k++) sum[at * 2 + k] += from[k] * s->volume / 0xffff;
            at += n, s->offset += (unsigned)n * 4, s->frames += (unsigned)n;
            if (b->dwBufferLength - s->offset < 4) b->dwFlags |= WHDR_DONE, s->head++, s->offset = 0, done = 1;
        }
        if (done && s->event) tell[told++] = s->event;
    }
    pthread_mutex_unlock(&lock);
    for (int k = 0; k < count * 2; k++) out[k] = (int16_t)(sum[k] > 32767 ? 32767 : sum[k] < -32768 ? -32768 : sum[k]);
    for (int i = 0; i < told; i++) SetEvent(tell[i]);
}

MMRESULT waveOutOpen(HWAVEOUT *out, UINT device, const WAVEFORMATEX *f, DWORD_PTR event, DWORD_PTR user, DWORD flags) {
    static int started;
    (void)device, (void)user;
    *out = NULL;
    if (f->wFormatTag != WAVE_FORMAT_PCM || f->wBitsPerSample != 16 || f->nChannels != 2 || f->nSamplesPerSec != 48000) {
        printf("audio: %u Hz with %u channels cannot be played\n", (unsigned)f->nSamplesPerSec, (unsigned)f->nChannels);
        return WRONG_FORMAT;
    }
    MMRESULT error = NO_ROOM;
    pthread_mutex_lock(&lock);
    if (!started) started = audio_start(fill, NULL);
    for (int i = 0; started && i < STREAMS && error; i++) {
        if (streams[i].open) continue;
        streams[i] = (struct stream){.open = 1, .playing = 1, .volume = 0xffff, .event = flags & CALLBACK_EVENT ? (HANDLE)event : NULL};
        *out = (HWAVEOUT)&streams[i];
        error = MMSYSERR_NOERROR;
    }
    if (!started) error = MMSYSERR_NODRIVER;
    pthread_mutex_unlock(&lock);
    return error;
}
MMRESULT waveOutPrepareHeader(HWAVEOUT h, WAVEHDR *b, UINT size) { (void)h, (void)size; b->dwFlags &= ~WHDR_DONE; return MMSYSERR_NOERROR; }
MMRESULT waveOutUnprepareHeader(HWAVEOUT h, WAVEHDR *b, UINT size) { (void)h, (void)b, (void)size; return MMSYSERR_NOERROR; }
MMRESULT waveOutWrite(HWAVEOUT h, WAVEHDR *b, UINT size) {
    struct stream *s = (struct stream *)h;
    MMRESULT error = NO_ROOM;
    (void)size;
    pthread_mutex_lock(&lock);
    if (s->tail - s->head < BLOCKS) b->dwFlags &= ~WHDR_DONE, s->block[s->tail++ % BLOCKS] = b, error = MMSYSERR_NOERROR;
    pthread_mutex_unlock(&lock);
    return error;
}
static MMRESULT play(HWAVEOUT h, int on) {
    pthread_mutex_lock(&lock);
    ((struct stream *)h)->playing = on;
    pthread_mutex_unlock(&lock);
    return MMSYSERR_NOERROR;
}
MMRESULT waveOutPause(HWAVEOUT h) { return play(h, 0); }
MMRESULT waveOutRestart(HWAVEOUT h) { return play(h, 1); }
MMRESULT waveOutReset(HWAVEOUT h) {                                             /* every block is done, and the count starts again */
    struct stream *s = (struct stream *)h;
    pthread_mutex_lock(&lock);
    for (; s->head != s->tail; s->head++) s->block[s->head % BLOCKS]->dwFlags |= WHDR_DONE;
    s->offset = 0, s->frames = 0;
    HANDLE event = s->event;
    pthread_mutex_unlock(&lock);
    if (event) SetEvent(event);
    return MMSYSERR_NOERROR;
}
MMRESULT waveOutSetVolume(HWAVEOUT h, DWORD v) {
    pthread_mutex_lock(&lock);
    ((struct stream *)h)->volume = (int)(v & 0xffff);
    pthread_mutex_unlock(&lock);
    return MMSYSERR_NOERROR;
}
MMRESULT waveOutGetPosition(HWAVEOUT h, MMTIME *t, UINT size) {
    (void)size;
    pthread_mutex_lock(&lock);
    t->wType = TIME_SAMPLES;
    t->u.sample = (DWORD)((struct stream *)h)->frames;
    pthread_mutex_unlock(&lock);
    return MMSYSERR_NOERROR;
}
MMRESULT waveOutClose(HWAVEOUT h) {
    pthread_mutex_lock(&lock);
    ((struct stream *)h)->open = 0;
    pthread_mutex_unlock(&lock);
    return MMSYSERR_NOERROR;
}
