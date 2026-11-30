/* A fixed pool of mono point sources. Called by the Audren mixer while it
   builds each frame. The Core Audio device callback only consumes the ring. */
#import <AVFoundation/AVFoundation.h>
#import "spatial_output.h"
#include <math.h>
#include <stdbool.h>

enum { SourceCount = 96, MaxFrames = 1024 };

@interface TotkSpatialOutput : NSObject {
@public
    AVAudioEngine *engine;
    AVAudioPCMBuffer *buffer;
    NSArray<AVAudioSourceNode *> *sources;
    AVAudioFrameCount frames;
    int channels, active;
    float input[SourceCount][MaxFrames];
    float bed[MaxFrames * 12];
    uint64_t keys[SourceCount];
    bool used[SourceCount];
}
@end
@implementation TotkSpatialOutput
@end

AppleSpatialOutput *apple_spatial_open(int rate, int frames, AudioChannelLayoutTag tag) {
    int channels = (int)AudioChannelLayoutTag_GetNumberOfChannels(tag);
    if (frames < 1 || frames > MaxFrames || channels < 2 || channels > 12) return NULL;
    @autoreleasepool {
        TotkSpatialOutput *m = [TotkSpatialOutput new];
        m->frames = (AVAudioFrameCount)frames;
        m->channels = channels;
        m->engine = [AVAudioEngine new];
        AVAudioEnvironmentNode *environment = [AVAudioEnvironmentNode new];
        [m->engine attachNode:environment];
        AVAudioFormat *mono = [[AVAudioFormat alloc] initStandardFormatWithSampleRate:rate channels:1];
        AVAudioChannelLayout *layout = [[AVAudioChannelLayout alloc] initWithLayoutTag:tag];
        AVAudioFormat *format = [[AVAudioFormat alloc] initStandardFormatWithSampleRate:rate channelLayout:layout];
        if (!mono || !format) return NULL;
        NSMutableArray<AVAudioSourceNode *> *sources = [NSMutableArray arrayWithCapacity:SourceCount];
        for (int i = 0; i < SourceCount; i++) {
            const float *samples = m->input[i];
            AVAudioSourceNode *source = [[AVAudioSourceNode alloc] initWithFormat:mono
                renderBlock:^OSStatus(BOOL *silence, const AudioTimeStamp *time, AVAudioFrameCount count, AudioBufferList *io) {
                    (void)time;
                    if (count > (AVAudioFrameCount)frames || io->mNumberBuffers != 1) return kAudio_ParamError;
                    memcpy(io->mBuffers[0].mData, samples, count * sizeof(float));
                    *silence = NO;
                    return noErr;
                }];
            [m->engine attachNode:source];
            [m->engine connect:source to:environment fromBus:0 toBus:(AVAudioNodeBus)i format:mono];
            [sources addObject:source];
        }
        NSError *error = nil;
        if (![m->engine enableManualRenderingMode:AVAudioEngineManualRenderingModeOffline format:format
                              maximumFrameCount:m->frames error:&error]) {
            fprintf(stderr, "[totk-audio] Apple spatial format failed: %s\n", error.localizedDescription.UTF8String);
            return NULL;
        }

        AVAudioMixerNode *finalMixer = [AVAudioMixerNode new];
        [m->engine attachNode:finalMixer];
        [m->engine connect:environment to:finalMixer fromBus:0 toBus:0 format:format];
        float *bed = m->bed;
        AVAudioSourceNode *bedSource = [[AVAudioSourceNode alloc] initWithFormat:format
            renderBlock:^OSStatus(BOOL *silence, const AudioTimeStamp *time, AVAudioFrameCount count, AudioBufferList *io) {
                (void)time;
                if (count > (AVAudioFrameCount)frames || io->mNumberBuffers != (UInt32)channels) return kAudio_ParamError;
                for (int c = 0; c < channels; c++)
                    for (AVAudioFrameCount i = 0; i < count; i++)
                        ((float *)io->mBuffers[c].mData)[i] = bed[i * 12 + c];
                *silence = NO;
                return noErr;
            }];
        [m->engine attachNode:bedSource];
        [m->engine connect:bedSource to:finalMixer fromBus:0 toBus:1 format:format];
        [m->engine connect:finalMixer to:m->engine.outputNode format:format];
        if (![m->engine startAndReturnError:&error]) {
            fprintf(stderr, "[totk-audio] Apple spatial engine failed: %s\n", error.localizedDescription.UTF8String);
            return NULL;
        }
        environment.outputType = AVAudioEnvironmentOutputTypeExternalSpeakers;
        environment.distanceAttenuationParameters.referenceDistance = 8.0f;
        for (AVAudioSourceNode *source in sources) {
            source.sourceMode = AVAudio3DMixingSourceModePointSource;
            source.renderingAlgorithm = AVAudio3DMixingRenderingAlgorithmAuto;
            source.position = AVAudioMake3DPoint(0, 0, -1);
        }
        m->sources = sources;
        m->buffer = [[AVAudioPCMBuffer alloc] initWithPCMFormat:format frameCapacity:m->frames];
        if (!m->buffer) { [m->engine stop]; return NULL; }
        return (__bridge_retained void *)m;
    }
}

void apple_spatial_close(AppleSpatialOutput *output) {
    if (!output) return;
    @autoreleasepool {
        TotkSpatialOutput *m = (__bridge_transfer TotkSpatialOutput *)output;
        [m->engine stop];
    }
}

int apple_spatial_source(AppleSpatialOutput *output, uint32_t id, uint32_t node,
                          const float position[3], const float *samples, float gain) {
    if (!isfinite(gain) || gain < 0) return 0;
    TotkSpatialOutput *m = (__bridge TotkSpatialOutput *)output;
    uint64_t key = (((uint64_t)id + 1) << 32) | node;
    int slot = -1;
    for (int i = 0; i < SourceCount; i++) {
        if (m->keys[i] == key) { slot = i; break; }
        if (!m->used[i] && (slot < 0 || !m->keys[i])) slot = i;
    }
    if (slot < 0 || m->used[slot]) return 0;
    m->keys[slot] = key;
    m->used[slot] = true;
    m->active++;
    AVAudioSourceNode *source = m->sources[(NSUInteger)slot];
    source.position = AVAudioMake3DPoint(position[0], position[1], position[2]);
    for (AVAudioFrameCount i = 0; i < m->frames; i++) m->input[slot][i] = samples[i] * gain;
    return 1;
}

int apple_spatial_render(AppleSpatialOutput *output, const float *bed, int bed_channels, float *result) {
    TotkSpatialOutput *m = (__bridge TotkSpatialOutput *)output;
    @autoreleasepool {
        for (int i = 0; i < SourceCount; i++) {
            if (!m->used[i]) memset(m->input[i], 0, m->frames * sizeof(float));
            m->used[i] = false;
        }
        int active = m->active;
        m->active = 0;
        memset(result, 0, (size_t)m->frames * 12 * sizeof(float));
        memset(m->bed, 0, sizeof m->bed);
        for (AVAudioFrameCount i = 0; i < m->frames; i++)
            for (int c = 0; c < bed_channels && c < 6; c++)
                if (m->channels == 2 && bed_channels == 6) {
                    if (c == 0) m->bed[i * 12] = bed[i*6] + 0.7071f * (bed[i*6+2] + bed[i*6+4]);
                    if (c == 1) m->bed[i * 12+1] = bed[i*6+1] + 0.7071f * (bed[i*6+2] + bed[i*6+5]);
                } else if (c < m->channels) m->bed[i * 12 + c] = bed[i * bed_channels + c];
        NSError *error = nil;
        AVAudioEngineManualRenderingStatus status = [m->engine renderOffline:m->frames toBuffer:m->buffer error:&error];
        if (status != AVAudioEngineManualRenderingStatusSuccess || m->buffer.frameLength != m->frames) return -1;
        float *const *channels = m->buffer.floatChannelData;
        for (int c = 0; c < m->channels; c++) {
            const float *src = channels[c];
            for (AVAudioFrameCount i = 0; i < m->frames; i++) result[i * 12 + c] = src[i];
        }
        return active;
    }
}
