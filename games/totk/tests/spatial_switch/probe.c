/* Compile the actual spatial-capable mixer, exercise its disabled path and
   optionally inspect the real Core Audio device format. No game data needed. */
#define main routing_main
#include "../audio_routing/probe.c"
#undef main
#include "../../runtime/spatial_settings.h"
#include <assert.h>

static const char *setting;
int runtime_setting_word(const char *name, char *word, size_t size) {
    assert(!strcmp(name, "spatial-audio.txt"));
    if (!setting) return 0;
    snprintf(word, size, "%s", setting);
    return 1;
}
int runtime_spatial_listener_pose(float *pose) {
    (void)pose; runtime_fail("listener lookup with spatial audio disabled");
}
int runtime_spatial_voice_position(uint32_t id, uint32_t node, const float *listener, float *position) {
    (void)id; (void)node; (void)listener; (void)position;
    runtime_fail("object lookup with spatial audio disabled");
}
void runtime_spatial_trace_pcm(uint32_t id, uint32_t node, uint32_t rate, const float *samples, uint32_t frames) {
    (void)id; (void)node; (void)rate; (void)samples; (void)frames;
}

int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "device")) {
        unsetenv("TOTK_AUDIO_OFF");
        Mixer *m = calloc(1, sizeof *m); m->frame = 240; m->channels = 6;
        output_open(m, 48000);
        assert(m->unit_ok);
        AudioStreamBasicDescription format = {0}; UInt32 size = sizeof format;
        assert(!AudioUnitGetProperty(m->unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &format, &size));
        AudioChannelLayout layout = {0}; size = sizeof layout;
        assert(!AudioUnitGetProperty(m->unit, kAudioUnitProperty_AudioChannelLayout, kAudioUnitScope_Input, 0, &layout, &size));
        printf("channels=%u layout=%u spatial=%d\n", (unsigned)format.mChannelsPerFrame,
               (unsigned)layout.mChannelLayoutTag, m->spatial != NULL);
        AudioOutputUnitStop(m->unit); AudioUnitUninitialize(m->unit); AudioComponentInstanceDispose(m->unit);
        apple_spatial_close(m->spatial); free(m->height_ring); free(m);
        return 0;
    }
    unsetenv("TOTK_SPATIAL_OVERRIDE");
    assert(!spatial_audio_choice());
    setting = "1\n"; assert(spatial_audio_choice());
    setting = "0\n"; assert(!spatial_audio_choice());
    setting = "1garbage"; assert(!spatial_audio_choice());
    setting = "1\n"; setenv("TOTK_SPATIAL_OVERRIDE", "0", 1); assert(!spatial_audio_choice());
    setting = "0\n"; setenv("TOTK_SPATIAL_OVERRIDE", "1", 1); assert(spatial_audio_choice());
    unsetenv("TOTK_SPATIAL_OVERRIDE");
    setenv("TOTK_SPATIAL_OUTPUT", "0", 1);
    setenv("TOTK_SPATIAL_OUTPUT_TEST", "12", 1); /* the test knob cannot bypass the master switch */
    return routing_main();
}
