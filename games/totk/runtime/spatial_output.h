#pragma once
#include <stdint.h>
#include <AudioToolbox/AudioToolbox.h>

enum { SPATIAL_HEIGHT_CHANNELS = 12 };
typedef void AppleSpatialOutput;
AppleSpatialOutput *apple_spatial_open(int rate, int frames, AudioChannelLayoutTag layout);
void apple_spatial_close(AppleSpatialOutput *output);
int apple_spatial_source(AppleSpatialOutput *output, uint32_t id, uint32_t node,
                          const float position[3], const float *samples, float gain);
int apple_spatial_render(AppleSpatialOutput *output, const float *bed, int bed_channels, float *result);
