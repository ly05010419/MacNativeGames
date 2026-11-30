#pragma once
#include <stdint.h>

enum { SPATIAL_HEIGHT_CHANNELS = 4 };
typedef void AppleSpatialOutput;
AppleSpatialOutput *apple_spatial_open(int rate, int frames, int channels);
void apple_spatial_close(AppleSpatialOutput *output);
void apple_spatial_source(AppleSpatialOutput *output, uint32_t id, uint32_t node,
                          const float position[3], const float *samples, float gain);
int apple_spatial_render(AppleSpatialOutput *output, float *height);
