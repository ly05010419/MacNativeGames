/* The map screen's ground among the UI's quads (nvn_mtl.m totk_uw_wide_ui, botw_uw_backdrop). Tears of the Kingdom and Breath
   of the Wild, Switch 1 and 2, draw the map's ground into a picture wider than the Switch's screen (2250 x 1080, NS2
   3000 x 1440) and show it with one quad at NDC -1.172..1.172, under the markers. That quad covers the 16:9 layout (cover 1
   of ui2d_quad_covers_screen) like a backdrop, but must be squeezed with its markers: kept at the screen's width, the ground
   no longer met them. `box` is x0, x1, y0, y1. Tested in tests/test_ui_map_picture.py. */
#pragma once
static inline int ui_map_picture(int cover, const float box[4]) { return cover == 1 && (box[0] < -1.05f || box[1] > 1.05f); }
