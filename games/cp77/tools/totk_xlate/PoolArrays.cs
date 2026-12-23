// Typed immutable GPU descriptor tables. Layout reference: ChiefSZ13/nxnative
// ee9b7765, dmsh_build.py pool_arrays (MIT). Host implementation is ours.
using System;
using System.Collections.Generic;
using System.Linq;
using System.Text.RegularExpressions;
static partial class ShaderService
{
    static string PoolArrays(string src)
    {
        Match body=Regex.Match(src,@"struct spvDescriptorSetBuffer0\s*\{(.*?)\};",RegexOptions.Singleline);
        if(!body.Success)return src;
        var pools=new Dictionary<string,string>();
        string members=Regex.Replace(body.Groups[1].Value,@"^(\s*)array<(.+), (\d+)> (\w+) \[\[id\(",m=>{
            // The untraced-handle fallback names contain the handle word _cb0_40000000 (…_40000001 for a buffer's row table): an image's may carry a format suffix after it (Ryujinx BindlessElimination: cp_i2d_cb0_40000000_, cp_ib_cb0_40000000_r32ui).
            string nm=m.Groups[4].Value;
            int handle=nm.IndexOf("_cb0_4000000",StringComparison.Ordinal);
            bool fallback=handle>=0&&(nm.Length-handle==13||nm.Length-handle==14||nm[handle+13]=='_'||nm[handle+13]=='1');
            if(!fallback||int.Parse(m.Groups[3].Value)<4096)return m.Value;
            pools.Add(m.Groups[4].Value,m.Groups[2].Value);
            return m.Groups[1].Value+"constant spvPool_"+m.Groups[4].Value+"* "+m.Groups[4].Value+" [[id(";
        },RegexOptions.Multiline);
        if(pools.Count==0)return src;
        int aid=0;
        members=Regex.Replace(members,@"^(\s*)(.+?)\s+(\w+)\s*\[\[id\((\d+)\)\]\];",m=>{
            string text=$"{m.Groups[1].Value}{m.Groups[2].Value} {m.Groups[3].Value} [[id({aid})]];";
            Match a=Regex.Match(m.Groups[2].Value,@"^array<.+, (\d+)>$");aid+=a.Success?int.Parse(a.Groups[1].Value):1;return text;
        },RegexOptions.Multiline);
        string structs=string.Concat(pools.Select(p=>$"struct spvPool_{p.Key} {{ uint n; array<{p.Value}, 1> e; }};\n"));
        src=src[..body.Index]+structs+src[body.Index..body.Groups[1].Index]+members+src[(body.Groups[1].Index+body.Groups[1].Length)..];
        foreach(string name in pools.Keys){
            int pos=0;var output=new System.Text.StringBuilder();
            foreach(Match m in Regex.Matches(src,@"([\w.]+)\."+Regex.Escape(name)+@"\[")){
                if(m.Index<pos)continue;int depth=1,end=m.Index+m.Length;
                while(depth!=0){if(end>=src.Length)throw new RuntimeError("unbalanced pool index: "+name);char c=src[end++];depth+=c=='['?1:c==']'?-1:0;}
                string b=m.Groups[1].Value+"."+name,index=src[(m.Index+m.Length)..(end-1)];
                output.Append(src[pos..m.Index]).Append($"(&{b}->e[0])[min(uint({index}), {b}->n)]");pos=end;
            }
            src=output.Append(src[pos..]).ToString();
            int reads=Regex.Matches(src,@"\."+Regex.Escape(name)+@"->e\[0\]\)\[").Count;
            if(Regex.Matches(src,@"\b"+Regex.Escape(name)+@"\b").Count!=reads*2+1)throw new RuntimeError("unhandled pool resource use: "+name);
        }
        // Apple Silicon Metal: texture2d<float>::read() on an integer pixel format (R8Uint/R16Uint/R32Uint, e.g. CP77
        // deferred-lighting tile mask 3c76ceba0a6f522f) is undefined and returns 0.0f. When a bindless texture-pool .read()
        // result is only ever consumed via as_type<int>/as_type<uint>, cast the same MTLResourceID pool pointer to
        // texture*<uint> and bitcast the uint result back to floatN (zero extra bindings, exact integer read).
        var uintPools=new Dictionary<string,string>();
        src=Regex.Replace(src,@"^(\s*)(?:(float[234]?)\s+)?(_\d+)\s*=\s*\(&spvDescriptorSet0\.(\w+)->e\[0\]\)(\[[^\]]+\]\.read\([^;]+);",m=>{
            string indent=m.Groups[1].Value,ty=m.Groups[2].Value,varName=m.Groups[3].Value,pool=m.Groups[4].Value,tail=m.Groups[5].Value;
            if(!pools.TryGetValue(pool,out string elem)||!elem.Contains("<float>",StringComparison.Ordinal)||Regex.IsMatch(pool,@"^[a-z]+_i"))return m.Value;
            string declTy=ty;
            if(string.IsNullOrEmpty(declTy)){
                Match dm=Regex.Match(src,@"\b(float[234]?)\s+"+Regex.Escape(varName)+@"\s*[;=]");
                if(!dm.Success)return m.Value;
                declTy=dm.Groups[1].Value;
            }
            string rest=src[(m.Index+m.Length)..];
            int allUses=Regex.Matches(rest,@"\b"+Regex.Escape(varName)+@"\b").Count;
            if(allUses==0)return m.Value;
            int intUses=Regex.Matches(rest,@"as_type<u?int\d*>\(\s*"+Regex.Escape(varName)+@"(?:\.[xyzw]+)?\s*\)").Count;
            if(intUses!=allUses)return m.Value;
            uintPools[pool]=elem.Replace("<float>","<uint>",StringComparison.Ordinal);
            string lhs=string.IsNullOrEmpty(ty)?$"{varName} =":$"{ty} {varName} =";
            return $"{indent}{lhs} as_type<{declTy}>((&((constant spvPool_u_{pool}*)spvDescriptorSet0.{pool})->e[0]){tail});";
        },RegexOptions.Multiline);
        if(uintPools.Count>0){
            string uStructs=string.Concat(uintPools.Select(p=>$"struct spvPool_u_{p.Key} {{ uint n; array<{p.Value}, 1> e; }};\n"));
            int ins=src.IndexOf("struct spvDescriptorSetBuffer0",StringComparison.Ordinal);
            if(ins>=0)src=src[..ins]+uStructs+src[ins..];
        }
        // Same for bindless image-pool .write(): writing float4(as_type<float>(uint_val), ...) through texture*<float, access::write>
        // onto an integer texture (e.g. R8Uint tile-mask in 7ae8b84b898f29c2 / e828b55bb15ff4da, or R32Uint indirect buffer in
        // 3c76ceba0a6f522f) converts subnormal floats to 0u on Apple Silicon Metal. Cast the pool to texture*<uint, ...> and
        // pass as_type<uint4>(float4(...)) so the exact integer bits are written.
        var uintImgPools=new Dictionary<string,string>();
        src=Regex.Replace(src,@"\(&spvDescriptorSet0\.(\w+)->e\[0\]\)(\[[^\]]+\]\.write\()float4\(([^,]+),([^,]+),([^,]+),([^)]+)\)",m=>{
            string pool=m.Groups[1].Value,mid=m.Groups[2].Value;
            string a0=m.Groups[3].Value.Trim(),a1=m.Groups[4].Value,a2=m.Groups[5].Value,a3=m.Groups[6].Value;
            if(!pools.TryGetValue(pool,out string elem)||!elem.Contains("<float,",StringComparison.Ordinal)||!Regex.IsMatch(pool,@"^[a-z]+_i"))return m.Value;
            // Exclude RG11B10F mantissa rounding (as_type<int>(f) + 65536 / 131072) which writes genuine floats into float3d/float2d LUTs (e.g. 857fbccd).
            bool isRound=Regex.IsMatch(a0,@"^as_type<float>\((_\d+)\)\z",RegexOptions.CultureInvariant)&&Regex.IsMatch(src[..m.Index],@"\bint\s+"+Regex.Match(a0,@"(_\d+)").Groups[1].Value+@"\s*=\s*_\d+\s*\+\s*(?:65536|131072)\s*;");
            if(isRound)return m.Value;
            bool isInt=a0.StartsWith("as_type<float>(",StringComparison.Ordinal)||Regex.IsMatch(a0,@"e-4[0-5]\b");
            if(!isInt&&Regex.IsMatch(a0,@"^_\d+\z")){
                Match dm=Regex.Match(src[..m.Index],@"\bfloat\s+"+Regex.Escape(a0)+@"\s*=\s*as_type<float>\(([^;]+)\);");
                if(dm.Success&&!dm.Groups[1].Value.Contains("spvDescriptorSet0",StringComparison.Ordinal))isInt=true;
            }
            if(!isInt)return m.Value;
            uintImgPools[pool]=elem.Replace("<float,","<uint,",StringComparison.Ordinal);
            return $"(&((constant spvPool_u_{pool}*)spvDescriptorSet0.{pool})->e[0]){mid}as_type<uint4>(float4({m.Groups[3].Value},{a1},{a2},{a3}))";
        });
        if(uintImgPools.Count>0){
            string uStructs=string.Concat(uintImgPools.Select(p=>$"struct spvPool_u_{p.Key} {{ uint n; array<{p.Value}, 1> e; }};\n"));
            int ins=src.IndexOf("struct spvDescriptorSetBuffer0",StringComparison.Ordinal);
            if(ins>=0)src=src[..ins]+uStructs+src[ins..];
        }
        return src;
    }
}
