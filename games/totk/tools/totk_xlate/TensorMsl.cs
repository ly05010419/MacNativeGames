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

    public static string Rewrite(string src)
    {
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
