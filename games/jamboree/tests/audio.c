/* Exercise the same four-channel setup on creation and parameter update. */
#include "audio_effects.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

_Noreturn void runtime_fail(const char *message) {
    fprintf(stderr, "%s\n", message);
    exit(2);
}

int main(int argc, char **argv) {
    (void)argv;
    AudrenReverbParam p = {
        .channel_max = 4, .channels = 4, .sample_rate = 48 << 14,
        .early_mode = 3, .early_gain = 10649, .pre_delay = 120 << 14,
        .late_mode = argc > 1 ? 5 : 4, .late_gain = 16384, .decay = 65536,
        .hf_decay = 9011, .coloration = 15564, .reverb_gain = 7372, .out_gain = 16384
    };
    AudioEffectDsp *s = audio_effect_create(4, &p, 3);
    assert(p.late_mode == 4);
    AudrenReverbParam hall = p;
    hall.late_mode = 1;
    AudioEffectDsp *reference = audio_effect_create(4, &hall, 3);
    float in[4][240] = {{1}}, a[4][240], b[4][240];
    float *input[6] = {in[0], in[1], in[2], in[3]};
    float *out[6] = {a[0], a[1], a[2], a[3]}, *other[6] = {b[0], b[1], b[2], b[3]};
    float peak = 0;
    for (int n = 0; n < 100; ++n) {
        if (n == 50) {
            p.status = hall.status = 1;
            audio_effect_update(s, &p);
            audio_effect_update(reference, &hall);
            assert(p.late_mode == 4);
        }
        audio_effect_process(s, input, out, 240);
        audio_effect_process(reference, input, other, 240);
        in[0][0] = 0;
        for (int i = 0; i < 4; ++i) for (int j = 0; j < 240; ++j) {
            assert(isfinite(a[i][j]) && a[i][j] == b[i][j]);
            peak = fmaxf(peak, fabsf(a[i][j]));
        }
    }
    assert(peak > 0);
    audio_effect_free(s);
    audio_effect_free(reference);
}
