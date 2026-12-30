/* Breath of the Wild 1.9.0 and Ocarina of Time (the objects only) on the Mac: motion for what the first draw's camera does not explain, shared by frame
   interpolation (totk_mfx.m) and edge smoothing (totk_taa.m). Both make their motion vectors from one camera and the
   G-buffer depth. That is wrong in two places:
   - inside a Divine Beast the G-buffer passes draw with two cameras (totk_moving_cam.inc): the first draw's follows the
     beast through the world, the rooms are drawn with one in the beast's own space;
   - what moves on its own (Link, enemies, horses) is not where the camera's motion puts it.
   The replay hands over the second camera and up to MOV_OBJECTS moving objects (totk_moving_obj.inc) each frame. The two
   kernels below try, for each pixel, the first camera, the second one, and the objects whose box on screen holds the
   pixel, and keep the reprojection that meets the previous frame's depth best. A frame with neither runs the kernel it ran
   before. Checked on synthetic depth by tests/moving_probe.m. */
#pragma once
#include <math.h>
#include <string.h>

enum { MOV_CAM = 84, MOV_OBJECTS = 8, MOV_FLOATS = 180 };   // MOV_FLOATS: struct X of the kernels
typedef struct {   // one consumer's copy of what the replay noted
    double cam[MOV_CAM], prev[MOV_CAM]; int cam_ok, prev_ok;   // the second camera, this and the previous frame
    int n, obj_cam[MOV_OBJECTS];                               // the camera an object is drawn with: 0 the first, 1 the second
    double step[MOV_OBJECTS][16], lo[MOV_OBJECTS][3], hi[MOV_OBJECTS][3];   // previous = step * current (row-major); box of its pieces' origins
} mov_state;

// 4x4 inverse (Gauss-Jordan, partial pivoting) and product, row-major, in double (world coordinates in the thousands)
static inline int mov_inv4(const double a_[16], double r[16]) {
    double a[16]; memcpy(a, a_, sizeof a);
    for (int i = 0; i < 16; i++) r[i] = i % 5 == 0;
    for (int c = 0; c < 4; c++) {
        int p = c; for (int k = c + 1; k < 4; k++) if (fabs(a[k * 4 + c]) > fabs(a[p * 4 + c])) p = k;
        if (fabs(a[p * 4 + c]) < 1e-12) return 0;
        if (p != c) for (int k = 0; k < 4; k++) { double t = a[c * 4 + k]; a[c * 4 + k] = a[p * 4 + k]; a[p * 4 + k] = t; t = r[c * 4 + k]; r[c * 4 + k] = r[p * 4 + k]; r[p * 4 + k] = t; }
        double s = 1.0 / a[c * 4 + c];
        for (int k = 0; k < 4; k++) { a[c * 4 + k] *= s; r[c * 4 + k] *= s; }
        for (int q = 0; q < 4; q++) if (q != c) { double f = a[q * 4 + c]; if (f != 0) for (int k = 0; k < 4; k++) { a[q * 4 + k] -= f * a[c * 4 + k]; r[q * 4 + k] -= f * r[c * 4 + k]; } }
    }
    return 1;
}
static inline void mov_mul4(const double a[16], const double b[16], double r[16]) {
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) { double s = 0; for (int k = 0; k < 4; k++) s += a[i * 4 + k] * b[k * 4 + j]; r[i * 4 + j] = s; }
}

static inline void mov_note_camera(mov_state *v, const float *c) {
    for (int i = 0; i < MOV_CAM; i++) v->cam[i] = c[i];
    v->cam_ok = c[56] > 0 && c[57] > c[56] && c[62] > 0 && c[70] > 0;   // near, far, aspect, field of view, as mfx_note_camera
}
static inline void mov_note_objects(mov_state *v, const double *step, const int *cam, const double *lo, const double *hi, int n) {
    v->n = n < 0 ? 0 : n > MOV_OBJECTS ? MOV_OBJECTS : n;
    for (int i = 0; i < v->n; i++) {
        memcpy(v->step[i], step + 16 * i, sizeof v->step[i]); v->obj_cam[i] = cam[i];
        memcpy(v->lo[i], lo + 3 * i, sizeof v->lo[i]); memcpy(v->hi[i], hi + 3 * i, sizeof v->hi[i]);
    }
}
static inline void mov_frame_done(mov_state *v) { memcpy(v->prev, v->cam, sizeof v->cam); v->prev_ok = v->cam_ok; }   // where the consumer keeps its previous camera
static inline void mov_frame_clear(mov_state *v) { v->cam_ok = 0; v->n = 0; }   // the replay notes both again each frame

/* Fills struct X (x: MOV_FLOATS floats) for this frame from the first camera's blocks (cam, prev) and v. Returns 1 when
   there is anything beside the first camera to try. Needs the previous frame's depth, so callers ask only when they have it. */
static inline int mov_fill(float *x, const mov_state *v, const double *cam, const double *prev, double yflip) {
    double vc[16], vp[16], ic[16], t[16], r[16]; int no = 0;
    memset(x, 0, MOV_FLOATS * sizeof *x);
    if (v->cam_ok && v->prev_ok) {   // the second camera: in both frames, without a jump (the bounds of camera_cut)
        double dx = v->cam[47] - v->prev[47], dy = v->cam[51] - v->prev[51], dz = v->cam[55] - v->prev[55];
        double f = v->cam[8] * v->prev[8] + v->cam[9] * v->prev[9] + v->cam[10] * v->prev[10];
        if (sqrt(dx * dx + dy * dy + dz * dz) <= 8.0 && f >= cos(25.0 * M_PI / 180.0) && mov_inv4(v->cam + 12, ic)) {
            mov_mul4(v->prev + 12, ic, r); x[0] = 1;
            for (int c = 0; c < 4; c++) for (int q = 0; q < 4; q++) x[4 + c * 4 + q] = (float)r[q * 4 + c];   // float4x4 is column-major
        }
    }
    for (int i = 0; i < v->n; i++) {
        if (v->obj_cam[i] && !(x[0] > 0)) continue;   // drawn with the second camera, not usable this frame
        memcpy(vc, (v->obj_cam[i] ? v->cam : cam) + 12, sizeof vc); memcpy(vp, (v->obj_cam[i] ? v->prev : prev) + 12, sizeof vp);
        if (!mov_inv4(vc, ic)) continue;
        // the box of its pieces' origins, 2.5 m wider each way (a body around its root), as a rectangle on screen
        double x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9; int behind = 0;
        for (int k = 0; k < 8 && !behind; k++) {
            double w[3]; for (int a = 0; a < 3; a++) w[a] = (k >> a & 1) ? v->hi[i][a] + 2.5 : v->lo[i][a] - 2.5;
            double cw = vc[12] * w[0] + vc[13] * w[1] + vc[14] * w[2] + vc[15];
            if (cw <= 1e-6) { behind = 1; break; }
            double px = (vc[0] * w[0] + vc[1] * w[1] + vc[2] * w[2] + vc[3]) / cw * 0.5 + 0.5;
            double py = 0.5 - 0.5 * yflip * (vc[4] * w[0] + vc[5] * w[1] + vc[6] * w[2] + vc[7]) / cw;
            x0 = fmin(x0, px); x1 = fmax(x1, px); y0 = fmin(y0, py); y1 = fmax(y1, py);
        }
        if (behind) { x0 = y0 = 0; x1 = y1 = 1; }   // it reaches behind the camera: the whole screen
        if (x1 < 0 || y1 < 0 || x0 > 1 || y0 > 1) continue;
        mov_mul4(v->step[i], ic, t); mov_mul4(vp, t, r);
        for (int c = 0; c < 4; c++) for (int q = 0; q < 4; q++) x[20 + no * 16 + c * 4 + q] = (float)r[q * 4 + c];
        x[148 + no * 4] = (float)x0; x[149 + no * 4] = (float)y0; x[150 + no * 4] = (float)x1; x[151 + no * 4] = (float)y1;
        no++;
    }
    x[1] = (float)no;
    return x[0] > 0 || no > 0;
}

/* How far off (relative depth) the cameras' motion must be before an object's is tried. Where a camera's motion is right the
   error was about 0.0001 (Ocarina of Time, 1920x1080, Link running, strafing and backing away; scored by warping each frame
   onto the next); 0.003 to 0.006 scored the same. */
#define MOV_X_MSL "constant float MOV_CAM_OFF = 0.003;\n" \
    "struct X { float alt, nobj, pad0, pad1; float4x4 reproj2; float4x4 robj[8]; float4 rect[8]; };\n"

/* Frame interpolation: appended to the source of mfx_mv (totk_mfx.m), whose struct P and vz it uses. The same still-world
   test as mfx_mv; a pixel no reprojection explains gets no motion, as there. */
static const char mfx_moving_msl[] = MOV_X_MSL
    // one reprojection's motion m, and the test against the previous depth: 2 it meets it (err: how far off, relative), 0 it
    // does not, 1 not testable (the sky, the border)
    "static int mfx_try(float4x4 R, float2 uv, float d0, depth2d<float, access::read> pd, constant P &p, thread float2 &m, thread float &err) {\n"
    "  m = 0.0; err = 3.4e38;\n"
    "  float4 c = R * float4(uv.x * 2.0 - 1.0, p.yflip * (1.0 - uv.y * 2.0), d0 * 2.0 - 1.0, 1.0);\n"
    "  if (c.w <= 1e-7) return 0;\n"
    "  float2 n = c.xy / c.w, prev = float2(n.x * 0.5 + 0.5, 0.5 - 0.5 * p.yflip * n.y);\n"
    "  m = (prev - uv) * p.size;\n"
    "  int2 q = int2(floor(prev * p.size));\n"
    "  if (!(d0 < 1.0 && all(q >= 1) && all(q < int2(p.size) - 1))) return 1;\n"
    "  float ze = vz(c.z / c.w * 0.5 + 0.5), zmin = 3.4e38, zmax = 0.0;\n"
    "  for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) {\n"
    "    float z = vz(pd.read(uint2(q + int2(x, y)))); zmin = min(zmin, z); zmax = max(zmax, z); err = min(err, fabs(z - ze) / ze); }\n"
    "  return (zmax <= zmin * 1.05 ? (ze >= zmin * 0.99 && ze <= zmax * 1.01) : err <= 0.01) ? 2 : 0;\n"
    "}\n"
    "kernel void mfx_mv_moving(depth2d<float, access::read> d [[texture(0)]], texture2d<float, access::write> mv [[texture(1)]],\n"
    "                          depth2d<float, access::read> pd [[texture(2)]], constant P &p [[buffer(0)]], constant X &x [[buffer(1)]],\n"
    "                          uint2 g [[thread_position_in_grid]]) {\n"
    "  if (g.x >= uint(p.size.x) || g.y >= uint(p.size.y)) return;\n"
    "  float2 uv = (float2(g) + 0.5) * p.inv_size, ma, mo, m = 0.0; float d0 = d.read(g), e, best = 3.4e38;\n"
    "  int first = mfx_try(p.reproj, uv, d0, pd, p, ma, e); bool have = first == 2;\n"
    "  if (have) { best = e; m = ma; }\n"
    "  if (x.alt > 0.5 && mfx_try(x.reproj2, uv, d0, pd, p, mo, e) == 2 && e < best) { best = e; m = mo; have = true; }\n"
    // an object's own motion only where the cameras' clearly does not meet the previous depth (MOV_CAM_OFF) and its does
    // much better: with the camera following Link both predict nearly the same depth on the ground around him, and the
    // smaller of two errors of 0.0001 is noise (Ocarina of Time, 2026-12-26: 7 % of the picture beside him had his motion)
    "  float cams = best;\n"
    "  for (int i = 0; i < int(x.nobj); i++) {\n"
    "    float4 r = x.rect[i]; if (uv.x < r.x || uv.y < r.y || uv.x > r.z || uv.y > r.w) continue;\n"
    "    if (mfx_try(x.robj[i], uv, d0, pd, p, mo, e) == 2 && cams > MOV_CAM_OFF && e < best * 0.5) { best = e; m = mo; have = true; }\n"
    "  }\n"
    "  if (!have && first == 1) m = ma;\n"
    "  if (any(isnan(m)) || any(isinf(m))) m = 0.0;\n"
    "  mv.write(float4(m, 0.0, 0.0), g);\n"
    "}\n";

/* Edge smoothing: appended to taa_kernels.h's source, whose struct P and lin it uses. As taa_mv, with the reactive mask
   taken from the reprojection that was kept, so what moves on its own keeps its history too. */
static const char taa_moving_msl[] = MOV_X_MSL
    // one reprojection's motion m; returns how far the previous depth there is from what it predicts (relative, nearest of
    // 3x3; 1e9: not testable, off screen or the sky)
    "static float taa_try(float4x4 R, float2 uv, float z, texture2d<float, access::read> pd, constant P &p, thread float2 &m) {\n"
    "  m = 0.0;\n"
    "  float4 c = R * float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, z * 2.0 - 1.0, 1.0);\n"
    "  if (c.w <= 1e-7) return 1e9;\n"
    "  float3 n = c.xyz / c.w; float2 puv = float2(n.x * 0.5 + 0.5, 0.5 - 0.5 * n.y);\n"
    "  m = (puv - uv) * p.size;\n"
    "  if (!(z < 1.0 && all(puv >= 0.0) && all(puv < 1.0))) return 1e9;\n"
    "  float le = lin(n.z * 0.5 + 0.5), best = 1e9; int2 q = int2(puv * p.size), hi = int2(p.size) - 1;\n"
    "  for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++)\n"
    "    best = min(best, abs(lin(pd.read(uint2(clamp(q + int2(x, y), int2(0), hi))).x) - le) / le);\n"
    "  return best;\n"
    "}\n"
    "kernel void taa_mv_moving(depth2d<float, access::read> d [[texture(0)]], texture2d<float, access::write> mv [[texture(1)]],\n"
    "                          texture2d<float, access::read> pd [[texture(2)]], texture2d<float, access::write> cd [[texture(3)]],\n"
    "                          texture2d<float, access::write> rm [[texture(4)]], constant P &p [[buffer(0)]], constant X &x [[buffer(1)]],\n"
    "                          uint2 g [[thread_position_in_grid]]) {\n"
    "  if (g.x >= uint(p.size.x) || g.y >= uint(p.size.y)) return;\n"
    "  float z = d.read(g), r = 0.0; float2 uv = (float2(g) + 0.5) * p.inv_size, m, mo;\n"
    "  float e = taa_try(p.reproj, uv, z, pd, p, m);\n"
    "  if (p.prev_valid > 0.5) {\n"
    "    if (x.alt > 0.5) { float eo = taa_try(x.reproj2, uv, z, pd, p, mo); if (eo < e) { e = eo; m = mo; } }\n"
    "    float cams = e;\n"   // as mfx_mv_moving: an object only where the cameras' motion is clearly off
    "    for (int i = 0; i < int(x.nobj) && cams > MOV_CAM_OFF; i++) {\n"
    "      float4 b = x.rect[i]; if (uv.x < b.x || uv.y < b.y || uv.x > b.z || uv.y > b.w) continue;\n"
    "      float eo = taa_try(x.robj[i], uv, z, pd, p, mo); if (eo < e * 0.5) { e = eo; m = mo; }\n"
    "    }\n"
    "    if (e < 1e8) r = saturate((e - 0.04) / 0.06);\n"   // taa_mv's ramp
    "  }\n"
    "  if (any(isnan(m)) || any(isinf(m))) m = 0.0;\n"
    "  if (isnan(r)) r = 0.0;\n"
    "  mv.write(float4(m, 0.0, 0.0), g); cd.write(float4(z, 0.0, 0.0, 0.0), g); rm.write(float4(r, 0.0, 0.0, 0.0), g);\n"
    "}\n";
