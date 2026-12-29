/* audio_ps5.c, with Affogato's headers (build.sh port fetches them) and the output played by the test */
#include <windows.h>
#include <mmsystem.h>
#include <stdbool.h>
#include "check.h"

static void (*fill)(int16_t *, int, void *);
static int events;
bool audio_start(void (*f)(int16_t *, int, void *), void *user) { (void)user; fill = f; return true; }
BOOL SetEvent(HANDLE h) { CHECK(h == (HANDLE)&events); events++; return TRUE; }

int main(void) {
    WAVEFORMATEX f = {.wFormatTag = WAVE_FORMAT_PCM, .nChannels = 6, .nSamplesPerSec = 48000, .wBitsPerSample = 16};
    HWAVEOUT a, b;
    CHECK(waveOutOpen(&a, 0, &f, 0, 0, 0) != MMSYSERR_NOERROR && !a);
    f.nChannels = 2;
    CHECK(waveOutOpen(&a, 0, &f, (DWORD_PTR)&events, 0, CALLBACK_EVENT) == MMSYSERR_NOERROR);
    CHECK(waveOutOpen(&b, 0, &f, 0, 0, 0) == MMSYSERR_NOERROR && a != b);

    static int16_t one[300 * 2], two[300 * 2], loud[256 * 2], out[256 * 2];
    for (int i = 0; i < 600; i++) one[i] = 100, two[i] = 200;
    for (int i = 0; i < 512; i++) loud[i] = 32767;
    WAVEHDR h1 = {.lpData = (char *)one, .dwBufferLength = sizeof one}, h2 = {.lpData = (char *)two, .dwBufferLength = sizeof two};
    WAVEHDR h3 = {.lpData = (char *)loud, .dwBufferLength = sizeof loud}, h4 = h3;
    waveOutPause(a);
    waveOutWrite(a, &h1, sizeof h1), waveOutWrite(a, &h2, sizeof h2);
    fill(out, 256, NULL);
    CHECK(out[0] == 0 && !events);                                  /* paused */
    waveOutRestart(a);
    fill(out, 256, NULL);
    CHECK(out[0] == 100 && out[511] == 100 && !(h1.dwFlags & WHDR_DONE) && !events);
    fill(out, 256, NULL);                                           /* on into the next block without a gap */
    CHECK(out[87] == 100 && out[88] == 200 && h1.dwFlags & WHDR_DONE && !(h2.dwFlags & WHDR_DONE) && events == 1);
    MMTIME t;
    waveOutGetPosition(a, &t, sizeof t);
    CHECK(t.u.sample == 512);
    fill(out, 256, NULL);                                           /* runs dry: silence, and only real samples are counted */
    waveOutGetPosition(a, &t, sizeof t);
    CHECK(out[2 * 88 - 1] == 200 && out[2 * 88] == 0 && t.u.sample == 600 && events == 2);

    waveOutWrite(a, &h3, sizeof h3), waveOutWrite(b, &h4, sizeof h4);
    waveOutSetVolume(b, 0x7fff);
    fill(out, 256, NULL);
    CHECK(out[0] == 32767);                                         /* two at once: cut off, not wrapped around */
    waveOutWrite(b, &h4, sizeof h4);
    fill(out, 256, NULL);
    CHECK(out[0] > 16300 && out[0] < 16400);
    waveOutWrite(b, &h4, sizeof h4);
    waveOutReset(b);
    waveOutGetPosition(b, &t, sizeof t);
    CHECK(h4.dwFlags & WHDR_DONE && t.u.sample == 0);
    waveOutClose(a), waveOutClose(b);
    puts("audio ok");
    return 0;
}
