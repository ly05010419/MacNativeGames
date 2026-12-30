#pragma once
/* Native FP16 scene is linear BT.709/extended-sRGB, including negative channels
 * for colors outside BT.709. Decode only legacy SDR/overlay input, exactly once. */
static NSString *totk_hdr_copy_source(void) {
    return @"#include <metal_stdlib>\nusing namespace metal;\n"
      "struct V{float4 p [[position]];};"
      "vertex V vs(uint i [[vertex_id]]){float2 u=float2((i<<1)&2,i&2);return{float4(u*2-1,0,1)};}"
      "fragment float4 fs(V v [[stage_in]],texture2d<float> t [[texture(0)]]){return t.read(uint2(v.p.xy));}";
}
/* A picture larger than its destination (a render above the window or screen size) is supersampling: each screen pixel
 * averages every texel it covers, in linear light (present_fetch). One bilinear tap per pixel uses them all only at
 * exactly 2x, and averages the stored gamma values. At or below the destination size the single tap is kept, so 1:1,
 * upscales and the overlay boxes drawn with this pipeline present as before. TOTK_PRESENT_BOX=0 keeps the single tap
 * everywhere. Read when the pipeline is built. */
static int present_box_on(void) { const char *e = getenv("TOTK_PRESENT_BOX"); return !(e && !strcmp(e, "0")); }
static NSString *totk_hdr_present_source(MTLPixelFormat format, BOOL hdrAvailable) {
    static const char *original=
        "#include <metal_stdlib>\nusing namespace metal;\n"
        "struct V { float4 p [[position]]; float2 uv; };\n"
        "vertex V vs(uint id [[vertex_id]]) { float2 uv = float2((id << 1) & 2, id & 2); V o; o.p = float4(uv * float2(2, -2) + float2(-1, 1), 0, 1); o.uv = uv; return o; }\n"
        "struct Crop { float4 rect; float4 edge; };\n"
        "float3 present_srgb_decode(float3 c) { return select(c/12.92,pow((max(c,float3(0))+0.055)/1.055,float3(2.4)),c>0.04045); }\n"
        "float3 present_srgb_encode(float3 c) { return select(c*12.92,1.055*pow(max(c,float3(0)),float3(1.0/2.4))-0.055,c>0.0031308); }\n"
        // mode 0: average the stored values (linear FP16); 1: decode sRGB per texel, average, encode; 2: decode, return linear
        "float4 present_fetch(texture2d<float> t, sampler s, float2 uv, float4 edge, uint mode) {\n"
        "    float2 size = float2(t.get_width(), t.get_height());\n"
        "    float2 f = float2(abs(dfdx(uv.x)), abs(dfdy(uv.y))) * size;   // texels per screen pixel\n"
        "    if (!PRESENT_BOX || (f.x <= 1.01 && f.y <= 1.01)) {\n"
        "        float4 v = t.sample(s, clamp(uv, edge.xy, edge.zw));\n"
        "        return mode == 2 ? float4(present_srgb_decode(v.rgb), v.a) : v;\n"
        "    }\n"
        "    f = clamp(f, 1.0, 4.0);\n"
        "    float2 p = uv * size, lo = max(p - f * 0.5, edge.xy * size - 0.5), hi = min(p + f * 0.5, edge.zw * size + 0.5);\n"
        "    int2 i0 = int2(floor(lo)), i1 = int2(ceil(hi)) - 1;\n"
        "    float4 sum = 0; float wsum = 0;\n"
        "    for (int y = i0.y; y <= i1.y && y < i0.y + 6; y++) {\n"
        "        float wy = min(hi.y, float(y + 1)) - max(lo.y, float(y));\n"
        "        for (int x = i0.x; x <= i1.x && x < i0.x + 6; x++) {\n"
        "            float w = (min(hi.x, float(x + 1)) - max(lo.x, float(x))) * wy;\n"
        "            float4 v = t.read(uint2(x, y));\n"
        "            if (mode != 0) v.rgb = present_srgb_decode(v.rgb);\n"
        "            sum += v * w; wsum += w;\n"
        "        }\n"
        "    }\n"
        "    float4 a = sum / max(wsum, 1e-6);\n"
        "    if (mode == 1) a.rgb = present_srgb_encode(a.rgb);\n"
        "    return a;\n"
        "}\n"
        "fragment float4 fs(V in [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]], constant Crop& c [[buffer(0)]]) { return present_fetch(t, s, in.uv * c.rect.zw + c.rect.xy, c.edge, 1); }\n";
    NSString *source=[NSString stringWithFormat:@"#define PRESENT_BOX %d\n%s",present_box_on(),original];
    if(!hdrAvailable)return source;
    BOOL edr=format==MTLPixelFormatRGBA16Float;
    NSString *helpers=@"\n"
        "float3 hdr_decode(float3 c) {\n"
        "    return select(c/12.92,pow((max(c,float3(0))+0.055)/1.055,float3(2.4)),c>0.04045);\n"
        "}\n"
        "float3 hdr_encode(float3 c) {\n"
        "    return select(c*12.92,1.055*pow(max(c,float3(0)),float3(1.0/2.4))-0.055,c>0.0031308);\n"
        "}\n"
        "// Bound the display gamut on a constant-luminance ray. The scene has already\n"
        "// been tone mapped: applying another highlight shoulder here would remap it.\n"
        "// Convert primaries numerically; the layer keeps extended-linear-sRGB metadata.\n"
        "float3 hdr_display_bound(float3 c,float headroom) {\n"
        "    c=select(c,float3(0),!isfinite(c));\n"
        "    float3 p=float3(dot(c,float3(0.822461969,0.177538031,0)),\n"
        "                    dot(c,float3(0.033194199,0.966805801,0)),\n"
        "                    dot(c,float3(0.017082631,0.072397441,0.910519928)));\n"
        "    float h=max(headroom,1.0);\n"
        "    float y=clamp(dot(p,float3(0.228974564,0.691738522,0.079286914)),0.0,h);\n"
        "    float3 d=p-y;\n"
        "    float scale=1.0;\n"
        "    for(uint i=0;i<3;i++) {\n"
        "        if(d[i]>1e-7)scale=min(scale,(h-y)/d[i]);\n"
        "        if(d[i]<-1e-7)scale=min(scale,-y/d[i]);\n"
        "    }\n"
        "    p=y+d*max(scale,0.0);\n"
        "    return float3(dot(p,float3(1.224940176,-0.224940176,0)),\n"
        "                  dot(p,float3(-0.042056955,1.042056955,0)),\n"
        "                  dot(p,float3(-0.019637555,-0.078636046,1.098273601)));\n"
        "}\n";
    source=[source stringByReplacingOccurrencesOfString:@"struct Crop" withString:[helpers stringByAppendingString:@"struct Crop"]];
    if(edr)source=[source stringByReplacingOccurrencesOfString:@"present_fetch(t, s, in.uv * c.rect.zw + c.rect.xy, c.edge, 1)" withString:@"present_fetch(t, s, in.uv * c.rect.zw + c.rect.xy, c.edge, 2)"];
    source=[source stringByAppendingFormat:@"\nstruct HDRCrop{float4 rect;float4 edge;float headroom;float uiWhite;float highlightBoost;};\nfragment float4 fshdr(V in [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]], constant HDRCrop& c [[buffer(0)]]) {float3 v=present_fetch(t,s,in.uv*c.rect.zw+c.rect.xy,c.edge,0).rgb; float3 rgb=hdr_display_bound(v*c.uiWhite,c.headroom);return float4(%@,1);}",edr?@"rgb":@"hdr_encode(rgb)"];
#if defined(GAME_TOTK2) && TARGET_OS_OSX
    source=[source stringByAppendingString:@"\nfragment float4 fssdrlinear(V in [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]], constant HDRCrop& c [[buffer(0)]]) { return float4(present_fetch(t,s,in.uv*c.rect.zw+c.rect.xy,c.edge,2).rgb,1); }\n"];
    /* Nintendo Switch 2's native HDR swapchain is PQ BT.2020 RGB10A2. Decode per tap into linear light before averaging
       when downscaling, convert to the Mac EDR layer's extended-linear sRGB using the paper white VI reports (203 nits),
       then constrain to the display's live headroom (or sRGB-encode for an SDR BGRA8 target). */
    source=[source stringByAppendingFormat:@"\n"
      "float3 hdr_pq_decode(float3 u) { const float m1=0.1593017578125, m2=78.84375, c1=0.8359375, c2=18.8515625, c3=18.6875; float3 p=pow(max(u,0.0),float3(1.0/m2)); return pow(max(p-c1,0.0)/max(c2-c3*p,1e-6),float3(1.0/m1)); }\n"
      "float3 present_fetch_pq(texture2d<float> t, sampler s, float2 uv, float4 edge) {\n"
      "    float2 size = float2(t.get_width(), t.get_height());\n"
      "    float2 f = float2(abs(dfdx(uv.x)), abs(dfdy(uv.y))) * size;\n"
      "    if (!PRESENT_BOX || (f.x <= 1.01 && f.y <= 1.01)) return hdr_pq_decode(t.sample(s, clamp(uv, edge.xy, edge.zw)).rgb);\n"
      "    f = clamp(f, 1.0, 4.0);\n"
      "    float2 p = uv * size, lo = max(p - f * 0.5, edge.xy * size - 0.5), hi = min(p + f * 0.5, edge.zw * size + 0.5);\n"
      "    int2 i0 = int2(floor(lo)), i1 = int2(ceil(hi)) - 1;\n"
      "    float3 sum = 0; float wsum = 0;\n"
      "    for (int y = i0.y; y <= i1.y && y < i0.y + 6; y++) {\n"
      "        float wy = min(hi.y, float(y + 1)) - max(lo.y, float(y));\n"
      "        for (int x = i0.x; x <= i1.x && x < i0.x + 6; x++) {\n"
      "            float w = (min(hi.x, float(x + 1)) - max(lo.x, float(x))) * wy;\n"
      "            sum += hdr_pq_decode(t.read(uint2(x, y)).rgb) * w; wsum += w;\n"
      "        }\n"
      "    }\n"
      "    return sum / max(wsum, 1e-6);\n"
      "}\n"
      "fragment float4 fspq(V in [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]], constant HDRCrop& c [[buffer(0)]]) { float3 nits=present_fetch_pq(t,s,in.uv*c.rect.zw+c.rect.xy,c.edge)*10000.0; float3 bt709=float3(dot(nits,float3(1.660491,-0.587642,-0.072850)),dot(nits,float3(-0.124550,1.132900,-0.008349)),dot(nits,float3(-0.018151,-0.100579,1.118730)))/203.0*max(c.uiWhite,0.25); float y=dot(bt709,float3(0.2126,0.7152,0.0722)); if(y>1.0) { float boosted=1.0+(y-1.0)*max(c.highlightBoost,0.5); bt709*=boosted/y; } float3 rgb=hdr_display_bound(bt709,c.headroom); return float4(%@,1); }\n", edr?@"rgb":@"hdr_encode(rgb)"];
    /* Native PQ is only used for a 10-bit RGB10A2 window queued after the game received an HDR VI answer. If the game
       keeps an 8-bit window, the presenter takes the BT.2446-A route (nxnative's fs_hdr_itm). */
    source=[source stringByAppendingString:@"\n"
      "constant float H_P_SDR=5.6969577, H_LOG_P_SDR=1.7399323, H_ITM_SMOOTH=0.12;\n"
      "constant float3x3 H_BT709_TO_LMS=float3x3(float3(0.2958197876,0.1562652588,0.0351760864),float3(0.6230921021,0.7272338867,0.1564789063),float3(0.0810847778,0.1164960938,0.8083459473));\n"
      "constant float3x3 H_LMS_TO_BT709=float3x3(float3(6.174011744,-1.324687945,-0.012237149),float3(-5.321641675,2.560882984,-0.264156258),float3(0.147625033,-0.236187040,1.276390909));\n"
      "constant float3x3 H_LMS_PQ_TO_ICTCP=float3x3(float3(0.5,1.61370003,4.37806224),float3(0.5,-3.32339620,-4.24553966),float3(0.0,1.70969617,-0.13252264));\n"
      "constant float3x3 H_ICTCP_TO_LMS_PQ=float3x3(float3(1.000000007,0.999999993,0.999999981),float3(0.008606475,-0.008606475,0.560046295),float3(0.111033535,-0.111033535,-0.320631968));\n"
      "float3 h_pq_oetf(float3 n) { float3 y=pow(max(n,0.0)/10000.0,float3(0.1593017578)); return pow((0.8359375+18.8515625*y)/(1.0+18.6875*y),float3(78.84375)); }\n"
      "float3 h_pq_eotf(float3 q) { float3 e=pow(max(q,0.0),float3(1.0/78.84375)); return 10000.0*pow(max(e-0.8359375,0.0)/max(18.8515625-18.6875*e,1e-20),float3(1.0/0.1593017578)); }\n"
      "float h_bt2446_a(float y,float4 u) { float yc=log(pow(max(y,1e-30),1.0/2.4)*(H_P_SDR-1.0)+1.0)/H_LOG_P_SDR; float y0=yc/1.0770; float y1=(-2.7811+sqrt(max(4.83307641-4.604*yc,0.0)))/-2.302; float y2=(yc-0.5)/0.5; float yp=y0<=0.7399?y0:y2>=0.9909?y2:y1; return pow(max((exp2(yp*u.z)-1.0)*u.w,0.0),2.4)*u.x; }\n"
      "fragment float4 fsitm(V in [[stage_in]], texture2d<float> t [[texture(0)]], sampler s [[sampler(0)]], constant HDRCrop& c [[buffer(0)]]) { float3 lin=present_fetch(t,s,in.uv*c.rect.zw+c.rect.xy,c.edge,2).rgb; float w=203.0; float peak=min(max(c.headroom,1.0)*w,10000.0); float p=1.0+32.0*pow(peak/10000.0,1.0/2.4); float4 u=float4(peak,p,log2(p),1.0/(p-1.0)); float y=max(dot(lin,float3(0.2126,0.7152,0.0722)),1e-20); float ys=y*w; float ya=max(h_bt2446_a(y,u),1e-30); float k=clamp(peak/w-1.0,0.0,H_ITM_SMOOTH); float a=log(ys),b=log(ya); if(b<=a-k) return float4(hdr_display_bound(lin*max(c.uiWhite,0.25),c.headroom),1); float h=k>0.0?max(k-abs(a-b),0.0)/k:0.0; float yo=exp(max(a,b)+k*h*h*0.25); float ratio=h_pq_oetf(float3(yo)).x/max(h_pq_oetf(float3(ys)).x,1e-9); float3 ictcp=H_LMS_PQ_TO_ICTCP*h_pq_oetf(H_BT709_TO_LMS*(lin*w)); float3 mapped=max(H_LMS_TO_BT709*h_pq_eotf(H_ICTCP_TO_LMS_PQ*(ictcp*ratio)),0.0)/w*max(c.uiWhite,0.25); return float4(hdr_display_bound(mapped,c.headroom),1); }\n"];
#endif
    return source;
}
