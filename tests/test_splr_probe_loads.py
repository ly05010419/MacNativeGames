"""Run the translated load pattern on real Metal with unique values at every offset."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

NVN = Path(__file__).resolve().parents[1] / 'games/totk/third_party/d2r_gfx/gfx/nvn'


@unittest.skipUnless(sys.platform == 'darwin', 'Metal')
class ProbeLoads(unittest.TestCase):
    def test_vector_loads_and_rejection(self):
        source = r'''
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import "splr_probe_load.h"
int main(void) { @autoreleasepool {
    NSMutableString *s = [NSMutableString stringWithString:
        @"#include <metal_stdlib>\nusing namespace metal;\n"
         "struct Buf { uint _m0[256]; };\n"
         "struct Set { const device Buf *fp_s1; const device Buf *fp_s3; };\n"
         "fragment float4 test(const device Buf &a [[buffer(0)]],device uint *out [[buffer(1)]]) {\n"
         "    Set spvDescriptorSet0={&a,&a};\n"];
    unsigned expected[233], n=0, idn=0;
    for (unsigned j=0;j<9;j++) {
        unsigned stride=j==8?80:112, base=idn+2, index=j==8?3:7-j;
        [s appendFormat:@"    uint _%u = %uu;\n    int _%u = as_type<int>(_%u) * %u;\n",
                        idn+1,index,base,idn+1,stride];
        idn=base;
        for (unsigned i=0;i<(j==8?17:27);i++) {
            unsigned offset=16+4*i+(j==8 && i?12:0);
            [s appendFormat:@"    int _%u = _%u + %u;\n"
                "    uint _%u = uint(int(uint(_%u) >> uint(2)));\n"
                "    float _%u = as_type<float>((*spvDescriptorSet0.fp_s%u)._m0[int(_%u)]);\n"
                "    out[%u]=as_type<uint>(_%u);\n",idn+1,base,offset,idn+2,idn+1,idn+3,j==8?3:1,idn+2,n,idn+3];
            idn+=3;
            expected[n++]=0x3f800000+(index*stride+offset)/4;
        }
    }
    [s appendString:@"    return float4(0);\n}\n"];
    NSString *v=splr_probe_loads(s);
    if(!v || [v componentsSeparatedByString:@"packed_uint3"].count!=9 ||
       [v componentsSeparatedByString:@"packed_uint4"].count!=53) return 1;
    for (NSString *bad in @[@"_2 + 20;",@"_2 + 15;",@"_2 + 124;"])
        if(splr_probe_loads([s stringByReplacingOccurrencesOfString:@"_2 + 16;" withString:bad])) return 2;
    if(splr_probe_loads([s stringByReplacingOccurrencesOfString:@"    int _6 =" withString:@"    if (true) {}\n    int _6 ="])) return 2;
    if(splr_probe_loads([s stringByReplacingOccurrencesOfString:@"int(_4)" withString:@"int(_3)"])) return 3;
    id<MTLDevice> device=MTLCreateSystemDefaultDevice();
    if(!device)return 77;
    NSError *error=nil;
    if(![device newLibraryWithSource:v options:nil error:&error]) { NSLog(@"%@",error); return 4; }
    // Execute once as a compute kernel to read back every scalar, including the final triplet.
    v=[v stringByReplacingOccurrencesOfString:@"fragment float4" withString:@"kernel void"];
    v=[v stringByReplacingOccurrencesOfString:@"return float4(0);" withString:@"return;"];
    id<MTLLibrary> lib=[device newLibraryWithSource:v options:nil error:&error];
    if(!lib) { NSLog(@"%@",error); return 5; }
    id<MTLComputePipelineState> pipeline=[device newComputePipelineStateWithFunction:
        [lib newFunctionWithName:@"test"] error:&error];
    if(!pipeline)return 6;
    uint32_t a[256];
    for(int i=0;i<256;i++)a[i]=0x3f800000+i;
    id<MTLBuffer> out=[device newBufferWithLength:sizeof expected options:MTLResourceStorageModeShared];
    id<MTLCommandQueue> queue=[device newCommandQueue];
    id<MTLCommandBuffer> cb=[queue commandBuffer];
    id<MTLComputeCommandEncoder> enc=[cb computeCommandEncoder];
    [enc setComputePipelineState:pipeline];
    [enc setBytes:a length:sizeof a atIndex:0];
    [enc setBuffer:out offset:0 atIndex:1];
    [enc dispatchThreadgroups:MTLSizeMake(1,1,1) threadsPerThreadgroup:MTLSizeMake(1,1,1)];
    [enc endEncoding]; [cb commit]; [cb waitUntilCompleted];
    return cb.error || memcmp(out.contents,expected,sizeof expected);
}}
'''
        with tempfile.TemporaryDirectory() as folder:
            src = Path(folder) / 'loads.m'
            binary = src.with_suffix('')
            src.write_text(source)
            subprocess.run(['clang', '-fobjc-arc', '-I', str(NVN), str(src), '-framework',
                            'Foundation', '-framework', 'Metal', '-o', str(binary)], check=True, timeout=60)
            run = subprocess.run([str(binary)], capture_output=True, text=True, timeout=30)
            if run.returncode == 77:
                self.skipTest('No Metal device')
            self.assertEqual(run.returncode, 0, run.stderr)
