/* Kairos C API demo: one simulated request.
 *
 * A prefill batch of 512 tokens, then 300 decode steps of one token each
 * (about 6 s). While it runs, "kairos status" in a second terminal shows the
 * SM clock: the driver default first, then the calibrated decode clock.
 */
/* nanosleep() is POSIX, not plain C: ask the C library for it (Linux). */
#ifndef _WIN32
#define _POSIX_C_SOURCE 199309L
#endif

#include "kairos/kairos.h"

#include <stdio.h>

#ifdef _WIN32
#include <windows.h>
static void sleep_ms(int ms) { Sleep((DWORD)ms); }
#else
#include <time.h>
static void sleep_ms(int ms) {
    struct timespec t = {ms / 1000, (ms % 1000) * 1000000L};
    nanosleep(&t, NULL);
}
#endif

int main(void) {
    printf("\n  kairos api demo   (library %s)\n\n", kairos_version());

    kairos_t* k = NULL;
    const kairos_status s = kairos_open(0, &k);
    if (s == KAIROS_BUSY || s == KAIROS_ERROR) {
        fprintf(stderr, "  %s\n\n", kairos_last_error());
        return (int)s;
    }
    if (s == KAIROS_NOT_CALIBRATED)
        printf("  Decode      not calibrated: the clock stays at the driver default\n");
    else
        printf("  Decode      %d MHz (calibrated)\n", kairos_decode_mhz(k));

    printf("  Prefill     512 tokens\n");
    kairos_on_batch(k, 512);
    sleep_ms(200);

    printf("  Decode      300 tokens, about 6 s\n");
    fflush(stdout);
    for (int i = 0; i < 300; ++i) {
        kairos_on_batch(k, 1);
        sleep_ms(20);
    }

    kairos_on_idle(k);
    printf("  Done        %d failed clock changes\n\n", kairos_errors(k));
    kairos_close(k);
    return 0;
}