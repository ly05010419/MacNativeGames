// HMMA.16816 (f16) on the GPU's matrix unit (#2560). TensorPass (patch 0006) turns every Ampere HMMA.16816 with an f16
// accumulator into a call of dmsh_hmma16816_f16, whose body spirv-cross writes from the per-lane emulation: each lane
// stores its fragments to the subgroup's 256 scratch words, then reads 16 A and B halves back and does 16 FMAs for each
// of its 4 results. Here the body becomes simdgroup_matrix code over the same scratch words. It accumulates in float as
// the emulation's FMAs do (the C fragments widened, the sums rounded to half once at the end), so the results are the
// emulation's bit for bit (tests/test_xlate_hmma_matrix.py, on the GPU). The movie upscaler network of Tears of
// the Kingdom (Switch 2 Edition) (241 calls, 2560x1440): 20.3 -> 3.6 ms a frame on an M4.
// Timing and layout as ChiefSZ13/nxnative ee9b7765 (MIT) and games/oot/tools/totk_xlate/TensorMsl.cs, which accumulate in
// half instead; the call keeps spirv-cross's qualifier (inline: 241 calls compile in 0.6 s).
using System;
using System.Linq;
using System.Text.RegularExpressions;

static class TensorMsl
{
    const string Name = "dmsh_hmma16816_f16";

    // L lane, B the subgroup's first scratch word, A0..A3, B0, B1, C0, C1 the fragments, D1 the second result, S the scratch
    const string Body = """
{
    int g = L >> 2, t = L & 3;
    S[B + (g << 3) + t] = uint(A0); S[B + ((g + 8) << 3) + t] = uint(A1);
    S[B + (g << 3) + t + 4] = uint(A2); S[B + ((g + 8) << 3) + t + 4] = uint(A3);
    S[B + 128 + (g << 3) + t] = uint(B0); S[B + 128 + (g << 3) + t + 4] = uint(B1);
    S[B + 192 + (g << 2) + t] = uint(C0); S[B + 192 + ((g + 8) << 2) + t] = uint(C1);
    simdgroup_barrier(mem_flags::mem_threadgroup);
    threadgroup half *h = (threadgroup half *)&S[B];
    simdgroup_half8x8 a00, a01, a10, a11, b0, b1, c0, c1;
    simdgroup_load(a00, h, 16, ulong2(0, 0)); simdgroup_load(a01, h, 16, ulong2(8, 0));
    simdgroup_load(a10, h, 16, ulong2(0, 8)); simdgroup_load(a11, h, 16, ulong2(8, 8));
    simdgroup_load(b0, h + 256, 16, ulong2(0, 0), true); simdgroup_load(b1, h + 256, 16, ulong2(8, 0), true);
    simdgroup_load(c0, h + 384, 8, ulong2(0, 0)); simdgroup_load(c1, h + 384, 8, ulong2(0, 8));
    simdgroup_float8x8 d0, d1;
    d0.thread_elements()[0] = float(c0.thread_elements()[0]); d0.thread_elements()[1] = float(c0.thread_elements()[1]);
    d1.thread_elements()[0] = float(c1.thread_elements()[0]); d1.thread_elements()[1] = float(c1.thread_elements()[1]);
    simdgroup_multiply_accumulate(d0, a00, b0, d0); simdgroup_multiply_accumulate(d0, a01, b1, d0);
    simdgroup_multiply_accumulate(d1, a10, b0, d1); simdgroup_multiply_accumulate(d1, a11, b1, d1);
    simdgroup_barrier(mem_flags::mem_threadgroup);
    threadgroup float *o = (threadgroup float *)&S[B];
    simdgroup_store(d0, o, 8, ulong2(0, 0)); simdgroup_store(d1, o, 8, ulong2(0, 8));
    simdgroup_barrier(mem_flags::mem_threadgroup);
    float2 r0 = float2(o[g * 8 + 2 * t], o[g * 8 + 2 * t + 1]), r1 = float2(o[(g + 8) * 8 + 2 * t], o[(g + 8) * 8 + 2 * t + 1]);
    simdgroup_barrier(mem_flags::mem_threadgroup);
    D1 = int(as_type<uint>(half2(r1)));
    return int(as_type<uint>(half2(r0)));
}
""";

    // Metal allows a kernel 32,768 bytes of threadgroup memory, the Switch 2 48 KB of shared memory. Where a shader's own
    // shared memory and the scratch are more than that together, the fragments are staged in two steps, A, then B and C
    // over it, in half the scratch (128 words a subgroup: the block B is at B >> 1), with the same results bit for bit.
    // Breath of the Wild (Switch 2 Edition)'s movie upscaler 074a9ff96bf17253: 24,320 + 9,216 bytes, now 24,320 + 4,608.
    const int ThreadgroupLimit = 32768;

    const string SmallStage = """
{
    int g = L >> 2, t = L & 3;
    threadgroup uint *s = &S[B >> 1];
    s[(g << 3) + t] = uint(A0); s[((g + 8) << 3) + t] = uint(A1);
    s[(g << 3) + t + 4] = uint(A2); s[((g + 8) << 3) + t + 4] = uint(A3);
    simdgroup_barrier(mem_flags::mem_threadgroup);
    threadgroup half *h = (threadgroup half *)s;
    simdgroup_half8x8 a00, a01, a10, a11, b0, b1, c0, c1;
    simdgroup_load(a00, h, 16, ulong2(0, 0)); simdgroup_load(a01, h, 16, ulong2(8, 0));
    simdgroup_load(a10, h, 16, ulong2(0, 8)); simdgroup_load(a11, h, 16, ulong2(8, 8));
    simdgroup_barrier(mem_flags::mem_threadgroup);
    s[(g << 3) + t] = uint(B0); s[(g << 3) + t + 4] = uint(B1);
    s[64 + (g << 2) + t] = uint(C0); s[64 + ((g + 8) << 2) + t] = uint(C1);
    simdgroup_barrier(mem_flags::mem_threadgroup);
    simdgroup_load(b0, h, 16, ulong2(0, 0), true); simdgroup_load(b1, h, 16, ulong2(8, 0), true);
    simdgroup_load(c0, h + 128, 8, ulong2(0, 0)); simdgroup_load(c1, h + 128, 8, ulong2(0, 8));

""";
    const string AfterStage = "    simdgroup_float8x8 d0, d1;\n";   // Body from here on is both layouts' (its results at &S[B])
    static readonly Regex Shared = new(@"\n    threadgroup spvUnsafeArray<uint, (\d+)> \w+;");   // the kernel's declarations

    static string SmallBody() => SmallStage + Body[Body.IndexOf(AfterStage, StringComparison.Ordinal)..].Replace("&S[B]", "&S[B >> 1]");

    // TensorPass's parameters: the lane, the block, A0..A3, B0, B1, C0, C1 by value, D1 out, the scratch
    static readonly Regex Head = new(@"\nint " + Name + @"\(" + string.Concat(System.Linq.Enumerable.Repeat(@"thread const int& (\w+), ", 10))
        + @"thread int& (\w+), threadgroup spvUnsafeArray<uint, \d+>& (\w+)\)\n\{\n");
    static readonly string[] Keys = { "L", "B", "A0", "A1", "A2", "A3", "B0", "B1", "C0", "C1", "D1", "S" };
    static readonly int[] Longest = { 2, 3, 4, 5, 6, 7, 8, 9, 10, 0, 1, 11 };   // so B is not taken out of B0 and B1

    // A shader whose matrix parts stay in registers (patch 0025, WarpMatrixRegisters) calls this helper instead, with B by rows. A lane of a
    // Metal SIMD-group holds two neighbours of an 8x8 SIMD-group matrix, as a warp's lane does: lane l those of row (l >> 1 & 3) + (l >> 2 & 4),
    // from column 2 (l & 1) + 4 (l >> 3 & 1) on (the layout MLX's steel/gemm/mma.h relies on, get_coord), the warp's lane n those of row n >> 2,
    // from column 2 (n & 3) on. So the kernel's lane and thread numbers become the warp's, the lane of each shuffle goes back, and every word is a
    // matrix part as it stands. No memory, no barrier, no shuffle, the same results bit for bit: the movie upscaler above with the whole of
    // patch 0025, 71 -> 23 ms of GPU time a frame on an M1 Pro (#2573).
    const string Fragments = "dmsh_hmma16816_f16_fragments";

    const string FragmentsBody = """
{
    simdgroup_half8x8 a00 = dmsh_part(A0), a10 = dmsh_part(A1), a01 = dmsh_part(A2), a11 = dmsh_part(A3), b0 = dmsh_part(B0), b1 = dmsh_part(B1);
    simdgroup_float8x8 d0 = dmsh_sum(C0), d1 = dmsh_sum(C1);
    simdgroup_multiply_accumulate(d0, a00, b0, d0); simdgroup_multiply_accumulate(d0, a01, b1, d0);
    simdgroup_multiply_accumulate(d1, a10, b0, d1); simdgroup_multiply_accumulate(d1, a11, b1, d1);
    D1 = dmsh_word(d1);
    return dmsh_word(d0);
}
""";

    const string FragmentsTools = """

inline uint dmsh_lane_in(uint l) { return (l & ~14u) | ((l & 6u) << 1) | ((l & 8u) >> 2); }   // Metal's lane -> the warp's
inline ushort dmsh_lane_out(uint n) { return ushort((n & ~14u) | ((n & 12u) >> 1) | ((n & 2u) << 2)); }   // and back
inline simdgroup_half8x8 dmsh_part(int w) { simdgroup_half8x8 m; half2 v = as_type<half2>(w); m.thread_elements()[0] = v.x; m.thread_elements()[1] = v.y; return m; }
inline simdgroup_float8x8 dmsh_sum(int w) { simdgroup_float8x8 m; float2 v = float2(as_type<half2>(w)); m.thread_elements()[0] = v.x; m.thread_elements()[1] = v.y; return m; }
inline int dmsh_word(simdgroup_float8x8 m) { return as_type<int>(half2(m.thread_elements()[0], m.thread_elements()[1])); }

""";

    static readonly Regex FragmentsHead = new(@"\nint " + Fragments + @"\(thread const int& \w+, " + string.Concat(
        new[] { "A0", "A1", "A2", "A3", "B0", "B1", "C0", "C1" }.Select(k => @"thread const int& (?<" + k + @">\w+), ")) + @"thread int& (?<D1>\w+)\)\n\{\n");

    static string InRegisters(string src)
    {
        Match m = FragmentsHead.Match(src);
        if (!m.Success) throw new Exception(Fragments + ": its parameters are not TensorPass's (lane, A0..A3, B0, B1, C0, C1, D1 out)");
        int open = m.Index + m.Length - 2, end = src.IndexOf("\n}\n", open, StringComparison.Ordinal);
        if (end < 0) throw new Exception(Fragments + ": body not closed");
        src = src[..open] + Regex.Replace(FragmentsBody, @"\b[A-D][0-3]\b", k => m.Groups[k.Value].Value) + src[(end + 2)..];

        Edit(@"(\bsimd_shuffle\([^;\n]*, )lane\)", "$1dmsh_lane_out(lane))");   // spirv-cross's spvSubgroupShuffle, of every type
        Edit(@"(\nkernel void main0\([^\n]*\buint gl_SubgroupInvocationID \[\[[^\n]*\)\n\{\n)", "$1    gl_SubgroupInvocationID = dmsh_lane_in(gl_SubgroupInvocationID);\n");
        if (src.Contains("gl_LocalInvocationID", StringComparison.Ordinal))   // a warp is 32 neighbours in x, its lane the number's low 5 bits
            Edit(@"(\nkernel void main0\([^\n]*\buint3 gl_LocalInvocationID \[\[[^\n]*\)\n\{\n)", "$1    gl_LocalInvocationID.x = dmsh_lane_in(gl_LocalInvocationID.x);\n");
        if (src.Contains("dmsh_hold", StringComparison.Ordinal))   // the B words held over a loop: volatile, or the compiler takes them back into registers and spills
            Edit(@"\bspvUnsafeArray<uint, (\d+)> dmsh_hold;", "volatile uint dmsh_hold[$1];");
        Edit(@"\nusing namespace metal;\n", "$0" + FragmentsTools);
        return src;

        void Edit(string pattern, string with)
        {
            string edited = Regex.Replace(src, pattern, with);
            if (edited == src) throw new Exception(Fragments + ": nothing in the shader matches " + pattern);
            src = edited;
        }
    }

    public static string Rewrite(string src)
    {
        if (src.Contains("\nint " + Fragments + "(", StringComparison.Ordinal)) return InRegisters(src);
        if (!src.Contains("\nint " + Name + "(", StringComparison.Ordinal)) return src;
        Match m = Head.Match(src);
        if (!m.Success) throw new Exception(Name + ": its parameters are not TensorPass's (lane, block, A0..A3, B0, B1, C0, C1, D1 out, scratch)");
        int open = m.Index + m.Length - 2, end = src.IndexOf("\n}\n", open, StringComparison.Ordinal);
        if (end < 0) throw new Exception(Name + ": body not closed");
        int shared = 0;
        foreach (Match d in Shared.Matches(src)) shared += 4 * int.Parse(d.Groups[1].Value);
        bool small = shared > ThreadgroupLimit;
        string body = small ? SmallBody() : Body;
        foreach (int i in Longest)
            body = Regex.Replace(body, @"(?<![A-Za-z0-9_])" + Keys[i] + @"(?![A-Za-z0-9_])", m.Groups[i + 1].Value);
        src = src[..open] + body + src[(end + 2)..];
        if (!small) return src;
        var scratch = new Regex(@"(threadgroup spvUnsafeArray<uint, )(\d+)(>&? " + m.Groups[12].Value + @"\b)");   // its declaration and every helper's parameter
        return scratch.Replace(src, d => d.Groups[1].Value + int.Parse(d.Groups[2].Value) / 2 + d.Groups[3].Value);
    }
}
