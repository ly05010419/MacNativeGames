// 着色器反射 json → 定长 C 数组（A：PC 链反射；B：Switch 原版翻译的反射，route = "B"，tools/dmsh_build.py 出）。
// B 新增种类：SBUFP = 存储缓冲设备指针（NVN 存储缓冲槽）；SUPPORT = Ryujinx 辅助常量；C1 = 着色器自带常数段（c[1]）；
//            DRV0 / DRV2 = NVN 驱动常量段 c[0]（存储缓冲地址表）/ c[2]（贴图与采样器句柄表）
// PC 着色器反射 json → 定长 C 数组（取着色器时转一次；每次绘制只遍历数组，不碰 NSDictionary / NSString）。
// 单测 tests/t_refl.m 拿真实反射手算期望。
// Shader reflection json → fixed-length C arrays (A: PC chain reflection; B: reflection produced by translating the original Switch shaders, route = "B", output of tools/dmsh_build.py).
// Kinds added by B: SBUFP = storage buffer device pointer (NVN storage buffer slot); SUPPORT = Ryujinx auxiliary constants; C1 = the shader's own constant segment (c[1]);
//            DRV0 / DRV2 = NVN driver constant segments c[0] (storage buffer address table) / c[2] (texture and sampler handle table)
// PC shader reflection json → fixed-length C arrays (converted once when the shader is fetched; each draw only walks the arrays and does not touch NSDictionary / NSString).
// Unit test tests/t_refl.m computes the expectations by hand from real reflection.
#pragma once
#include <stdint.h>

enum { NVN_RB_CBUF = 1, NVN_RB_SAMP, NVN_RB_TEX, NVN_RB_IMG, NVN_RB_TBUF,
       NVN_RB_SBUFP, NVN_RB_SUPPORT, NVN_RB_C1, NVN_RB_DRV0, NVN_RB_DRV2, NVN_RB_SAMPT, NVN_RB_UBOP, NVN_RB_SBUFU,
       NVN_RB_TEXP, NVN_RB_SAMPP, NVN_RB_GMEM, NVN_RB_GMEML, NVN_RB_GEO };   // GEO: a geometry-as-compute helper buffer, reg 0 vertex_output, 1 geometry_vb_output (the reader's vb_input), 2 geometry_ib_output, 3 vb_info, 4 trb_data (nvn_geometry_rt.inc)   // GMEM / GMEML (NVN2): the memory pool table and the write log of global memory reached through an address the shader loaded from memory (nvn_mtl.m gmem_map_gpu, gml_take)   // SBUFU（TOTK）：存储缓冲地址由着色器自己从用户 uniform 槽 reg 的偏移 off 处读出 | SBUFU (TOTK): the storage buffer address is loaded by the shader from byte offset off of user uniform slot reg   // UBOP：计算阶段 uniform 槽 r 的设备指针（Maxwell 计算阶段经 c0 地址表 + 全局内存读 uniform）   // SAMPT：采样器取自贴图槽 r 的合并句柄（高位 = 采样器号）   // 绑定种类（json 的 type）；IMG = 可写贴图（D3D u_r，NVN 图像槽 r）；TBUF = 类型化缓冲（D3D t_r Buffer<T>，NVN 贴图槽 r 的缓冲贴图） | UBOP: device pointer of compute-stage uniform slot r (the Maxwell compute stage reads uniforms via the c0 address table + global memory)   // SAMPT: the sampler is taken from the combined handle of texture slot r (high bits = sampler ID)   // Binding kind (type in the json); IMG = writable texture (D3D u_r, NVN image slot r); TBUF = typed buffer (D3D t_r Buffer<T>, buffer texture in NVN texture slot r)
enum { NVN_DPF_FLOAT = 0, NVN_DPF_UINT, NVN_DPF_SINT, NVN_DPF_DEPTH };            // 哑贴图像素类（由 msl_type 定） | Dummy texture pixel class (determined by msl_type)
enum { NVN_CT_FLOAT = 0, NVN_CT_UINT, NVN_CT_INT };                               // 顶点输入分量类型 | Vertex input component type
#ifdef GAME_WONDER2
#define NVN_UTEX_SLOT0 120   /* BindTexture slots from here up are kept for uniform-block handles */
#define NVN_UTEX_MAX 8
#endif
#define NVN_REFL_MAXB 64
#define NVN_REFL_MAXV 32

typedef struct {
    uint8_t kind, rw;        // rw：存储缓冲 access 为 read_write / write / device | rw: storage buffer access is read_write / write / device
    uint8_t dtt, dpf;        // 贴图槽未绑时的哑贴图：MTLTextureType 数值、像素类 | Dummy texture when the texture slot is unbound: MTLTextureType value, pixel class
    uint16_t reg, aid;       // D3D 寄存器号、参数缓冲内序号 | D3D register number, index within the argument buffer
    uint64_t pool_sources; // proven read-only storage sources; zero requires full preparation
    uint16_t off;            // SBUFU：uniform 块内的指针字节偏移 | SBUFU: byte offset of the pointer inside the uniform block
    uint8_t fetch;           // TEX：着色器按整数像素坐标读它（MSL `.read(`，nvn_mtl.m refl_mark_fetches） | TEX: the shader reads it by integer texel coordinates (MSL `.read(`)
    uint16_t rd;             // CBUF / UBOP（TOTK）：着色器从绑定起点最多读到的字节（载入时由 MSL 扫出，nvn_mtl.m msl_read_extents）；0 = 未知或有计算下标，按整段 | CBUF / UBOP (TOTK): bytes from the bound start the shader can read (scanned from the MSL at load, nvn_mtl.m msl_read_extents); 0 = unknown or a computed index: the whole bound range
} nvn_rbind;
typedef struct {
    int nb, abi, nv;         // 绑定数、参数缓冲槽、顶点输入数 | Binding count, argument buffer slot, vertex input count
    nvn_rbind b[NVN_REFL_MAXB];
    struct { uint8_t loc, ct, nvn; } v[NVN_REFL_MAXV];   // loc：Metal 顶点属性槽（DXBC 输入寄存器）；nvn：NVN 顶点属性号（HLSL 语义 ATTRn 的 n） | loc: Metal vertex attribute slot (DXBC input register); nvn: NVN vertex attribute number (the n of HLSL semantic ATTRn)
    uint64_t compare[2];     // 比较采样的贴图槽位图（reflection compare_slots） | Bitmap of the texture slots the shader compare-samples
    uint16_t tg[3];          // 计算线程组大小（无 = 0） | Compute thread group size (none = 0)
    uint8_t route_b, has_c1; // B 路线；有 c1 常数段 | Route B; has a c1 constant segment
#ifdef GAME_WONDER2
    // Texture slot NVN_UTEX_SLOT0 + i holds the 32-bit handle at byte utex[i].off of user uniform slot utex[i].reg,
    // read at each draw (nvn_mtl.m utex_fill; nvn_refl.m utex_slot). Ported from games/wonder.
    uint8_t nutex; struct { uint8_t reg; uint16_t off; } utex[NVN_UTEX_MAX];
#endif
    uint8_t drv_read[3];     // B：运行时读驱动段 c0 / c2（下标 0、2；出包时由 MSL 静态统计，tools/dmsh_build.py drv_reads） | B: reads driver segments c0 / c2 at runtime (indices 0, 2; gathered statically from the MSL at packaging time, tools/dmsh_build.py drv_reads)
    uint8_t drv_binst;       // B: reads c0+0x644, the draw's base instance (drv_reads word_offsets, or a computed c0 index; nvn_mtl.m drv_scan sets it from the MSL too)
    uint16_t c1_len;         // c1 常数段长度（B；全库 0 / 256 / 512 / 768） | Length of the c1 constant segment (B; 0 / 256 / 512 / 768 across the whole library)
    // 全覆盖首绘证明用（dmsh_build.py raster_facts；缺字段 = 不可证）：顶点——位置 xyz 原样取自属性 pos_attr（-1 = 否），w 为常数 1（pos_w1）或取同属性 .w；
    // 片元——可能丢弃、写 sample_mask、写出的颜色号位图
    // For the fully-covering-first-draw proof (dmsh_build.py raster_facts; missing field = not provable): vertex - position xyz taken as-is from attribute pos_attr (-1 = no), w is the constant 1 (pos_w1) or taken from the same attribute's .w;
    // fragment - may discard, writes sample_mask, bitmap of the color numbers written
    int8_t pos_attr; uint8_t pos_w1, may_discard, writes_smask, color_mask;
    // 合并 B 第 2 步（可读 tile 版本 <键>_bf，dmsh_fetch.py）：片元——可改采样 nfc 次（第 i 次：贴图槽 fc_reg、插值输出 fc_locn）、
    // 混用的贴图槽位图 fc_mixed（这些槽不得改读 tile）、输出 nfo 个（各自的颜色号 fo_color）；顶点——插值输出 locn 的 .xy 原样取自属性 uv_attr[locn]（-1 = 否）
    // Merge B step 2 (readable-tile version <key>_bf, dmsh_fetch.py): fragment - nfc redirectable samples (the i-th: texture slot fc_reg, interpolated output fc_locn),
    // bitmap fc_mixed of texture slots with mixed use (these slots must not be redirected to read the tile), nfo outputs (each with color number fo_color); vertex - .xy of interpolated output locn is taken as-is from attribute uv_attr[locn] (-1 = no)
    uint8_t nfc, fc_reg[32], fc_locn[32], nfo, fo_color[4]; uint64_t fc_mixed[2]; int8_t uv_attr[32];
    // 顶点——插值输出 locn 的 .x / .y = fma(属性 uv_aff_attr[locn] 的 .x / .y, 缩放, 偏移)，缩放 / 偏移引用 uniform：(槽 << 8) | (向量 << 2) | 分量
    // Vertex - .x / .y of interpolated output locn = fma(.x / .y of attribute uv_aff_attr[locn], scale, offset), where scale / offset reference a uniform: (slot << 8) | (vector << 2) | component
    int8_t uv_aff_attr[32]; uint16_t uv_aff[32][4];   // [sx, ox, sy, oy]
    uint8_t *c1;             // c1 常数段原样（B）：c1_len 字节，nvn_refl_from_json malloc（没有时 NULL），持有者释放（NvShader dealloc）| c1 constant segment as-is (B): c1_len bytes, malloc'd by nvn_refl_from_json (NULL without one), freed by its holder (NvShader's dealloc). It was a 4 KB array in every shader: Ocarina of Time 2026-11-16, 24,846 shaders, about 100 MB (mk8d's layer did the same first)
} nvn_refl;

/* The words of the NVN driver segments c0 / c2 the replay fills for a shader (nvn_mtl.m driver_bank_fill, and the copies of
   an indirect dispatch's counts), by the byte offset of the 32-bit word; every other word reads 0. stage: the host's
   numbering (0 vertex, 1 fragment, 3 task, 4 mesh, 5 compute). c0: the stage's storage buffer table {address, size} at
   0x110 / 0x510 / 0x670 / 0x770 / 0x310, the vertex point-size limit at 0x610, compute's thread-group counts {x, y, z} at
   0x200 and its uniform buffer table at 0x210. NVN2 compute shaders read the counts at 0x4 (seedds/nxnative dmsh_abi.h
   DMSH_C0_DISPATCH_NVN2; Tears of the Kingdom NS2's f841011d numbers its groups gy * c0[0x4] + gx): the replay writes them
   there in every game, but they count as filled only in a Switch 2 game, what a Switch 1 shader would read there being
   unknown. c2: the combined (0x20), separate texture (0x168) and sampler (0x568) handle tables. One table for the
   load-time scan of the MSL (drv_scan) and for the reflection's list of words the translator found unfilled
   (nvn_refl_from_json): the translator decides from a copy of its own (tools/totk_xlate/Service.cs DrvFillC0), which went
   without the NVN2 counts and so refused Tears of the Kingdom NS2's shader (2026-12-10).
   Vertex c0+0x644 is the draw's base instance (NVN_C0_BASE_INSTANCE): Maxwell's instance ID leaves it out, and GLSLC adds
   this word where a shader needs the absolute instance. Pokopia's 8 vertex shaders that read it (71a56745, 7f35ec13, ...)
   index their per-instance data by (gl_InstanceIndex - gl_BaseInstance) + c0[0x644], 32 bytes each, and were refused
   until 2026-12-11; seedds/nxnative dmsh_abi.h DMSH_C0_BASE_INSTANCE measured it on Pokémon Legends: Z-A's occlusion boxes
   (base instance 61, 62, ...). Only the vertex stage: no fragment, task or mesh shader is known to read it. 0x640 (added
   to the vertex ID) is not established and stays unfilled. */
#define NVN_C0_BASE_INSTANCE 0x644u
static inline int nvn_drv_word_filled(int stage, int bank, unsigned off) {
    if (bank == 2) return (off >= 0x20 && off < 0x120) || (off >= 0x168 && off < 0x968);
    if (bank != 0) return 0;
    switch (stage) {
    case 0: return (off >= 0x110 && off < 0x210) || off == 0x610 || off == NVN_C0_BASE_INSTANCE;
    case 1: return off >= 0x510 && off < 0x610;
    case 3: return off >= 0x670 && off < 0x770;
    case 4: return off >= 0x770 && off < 0x870;
#ifdef GAME_NS2
    case 5: return (off >= 0x4 && off < 0x10) || (off >= 0x200 && off < 0x410);
#else
    case 5: return off >= 0x200 && off < 0x410;
#endif
    default: return 0;
    }
}

#ifdef __OBJC__
#import <Foundation/Foundation.h>
// 成功 0；失败返回非 0 并把原因写进 err（未知绑定类型、超定长上限、字段缺失）
// 0 on success; on failure returns non-0 and writes the reason into err (unknown binding type, fixed-length limit exceeded, missing field)
int nvn_refl_from_json(NSDictionary *j, nvn_refl *out, char *err, int errlen);
#endif
