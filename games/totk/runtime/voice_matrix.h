/* Offline Apple Matrix Mixer for voice and submix contributions to each destination. */
#pragma once
#include <AudioToolbox/AudioToolbox.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

enum { MATRIX_INPUTS = 8 };
typedef struct {
    unsigned count;
} VoiceBatch;

typedef struct {
    AudioUnit unit;
    int frames;
    double time;
    VoiceBatch *batches;
    float *samples, *result;
    const float *active;
    unsigned used;
} VoiceMatrix;

static OSStatus matrix_input(void *ctx, AudioUnitRenderActionFlags *flags, const AudioTimeStamp *ts,
                             UInt32 bus, UInt32 frames, AudioBufferList *io) {
    (void)flags; (void)ts;
    VoiceMatrix *m = ctx;
    if (frames != (UInt32)m->frames || bus >= MATRIX_INPUTS || io->mNumberBuffers != 1 ||
        !io->mBuffers[0].mData || io->mBuffers[0].mDataByteSize < frames * sizeof(float))
        return kAudio_ParamError;
    if (bus < m->used) memcpy(io->mBuffers[0].mData, m->active + bus * frames, frames * sizeof(float));
    else memset(io->mBuffers[0].mData, 0, frames * sizeof(float));
    return noErr;
}

static void matrix_close(VoiceMatrix *m) {
    if (m->unit) { AudioUnitUninitialize(m->unit); AudioComponentInstanceDispose(m->unit); }
    free(m->batches); free(m->samples); free(m->result);
    memset(m, 0, sizeof *m);
}

static OSStatus matrix_volume(AudioUnit unit, AudioUnitScope scope, UInt32 element, float gain) {
    return AudioUnitSetParameter(unit, kMatrixMixerParam_Volume, scope, element, gain, 0);
}

static int matrix_open(VoiceMatrix *m, int destinations, int frames, double rate) {
    AudioComponentDescription desc = {kAudioUnitType_Mixer, kAudioUnitSubType_MatrixMixer, kAudioUnitManufacturer_Apple, 0, 0};
    AudioComponent component = AudioComponentFindNext(NULL, &desc);
    if (!component || AudioComponentInstanceNew(component, &m->unit)) return 0;
    UInt32 n = MATRIX_INPUTS, one = 1, maximum = frames;
    AudioStreamBasicDescription fmt = {rate, kAudioFormatLinearPCM, kAudioFormatFlagsNativeFloatPacked |
        kAudioFormatFlagIsNonInterleaved, 4, 1, 4, 1, 32, 0};
    AURenderCallbackStruct cb = {matrix_input, m};
    if (AudioUnitSetProperty(m->unit,kAudioUnitProperty_ElementCount,kAudioUnitScope_Input,0,&n,sizeof n) ||
        AudioUnitSetProperty(m->unit,kAudioUnitProperty_ElementCount,kAudioUnitScope_Output,0,&one,sizeof one) ||
        AudioUnitSetProperty(m->unit,kAudioUnitProperty_MaximumFramesPerSlice,kAudioUnitScope_Global,0,&maximum,sizeof maximum) ||
        AudioUnitSetProperty(m->unit,kAudioUnitProperty_StreamFormat,kAudioUnitScope_Output,0,&fmt,sizeof fmt)) goto fail;
    for (unsigned i=0;i<n;i++) {
        if (AudioUnitSetProperty(m->unit,kAudioUnitProperty_StreamFormat,kAudioUnitScope_Input,i,&fmt,sizeof fmt) ||
            AudioUnitSetProperty(m->unit,kAudioUnitProperty_SetRenderCallback,kAudioUnitScope_Input,i,&cb,sizeof cb)) goto fail;
    }
    if (AudioUnitInitialize(m->unit) || matrix_volume(m->unit,kAudioUnitScope_Global,UINT32_MAX,1) ||
        matrix_volume(m->unit,kAudioUnitScope_Output,0,1)) goto fail;
    for (unsigned i=0;i<n;i++) if (matrix_volume(m->unit,kAudioUnitScope_Input,i,1) ||
        matrix_volume(m->unit,kAudioUnitScope_Global,i<<16,1)) goto fail;
    m->frames=frames;
    m->batches=calloc(destinations,sizeof *m->batches);
    m->samples=calloc((size_t)destinations*n*frames,sizeof(float));
    m->result=calloc(frames,sizeof(float));
    if (m->batches && m->samples && m->result) return 1;
fail:
    matrix_close(m);
    return 0;
}

static void matrix_flush(VoiceMatrix *m, int dest, float *out) {
    VoiceBatch *batch=&m->batches[dest];
    if (!batch->count) return;
    float *input = m->samples + (size_t)dest * MATRIX_INPUTS * m->frames;
    /* Feed the sum from earlier batches back into the unit as its first input. */
    memcpy(input, out, m->frames * sizeof(float));
    m->used = batch->count + 1;
    m->active = input;
    AudioTimeStamp ts = {.mSampleTime = m->time, .mFlags = kAudioTimeStampSampleTimeValid};
    AudioBufferList io = {1, {{1, (UInt32)m->frames * sizeof(float), m->result}}};
    AudioUnitRenderActionFlags flags = 0;
    OSStatus err = AudioUnitRender(m->unit, &flags, &ts, 0, m->frames, &io);
    if (err) {
        fprintf(stderr, "[totk-audio] Apple Matrix Mixer render failed (%d)\n", (int)err);
        runtime_fail("Apple Matrix Mixer render failed");
    }
    memcpy(out, io.mBuffers[0].mData, m->frames * sizeof(float));
    m->time += m->frames;
    batch->count=0;
}

static void matrix_route(VoiceMatrix *m,int dest,float *out,const float *src,float gain) {
    VoiceBatch *batch=&m->batches[dest];
    if (batch->count == MATRIX_INPUTS - 1) matrix_flush(m, dest, out);
    unsigned i = ++batch->count;
    /* The unit smooths crosspoint changes. The guest supplies exact per-block gains,
       so scale at ingress and leave the crosspoints at unity. */
    float *samples=m->samples+((size_t)dest*MATRIX_INPUTS+i)*m->frames;
    for (int k=0;k<m->frames;k++) samples[k]=src[k]*gain;
}
