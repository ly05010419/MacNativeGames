/* Compare the production tiled resolve with its original FP32 reference on Metal. */
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "taa_resolve.h"
static id<MTLDevice> dev;
static id<MTLCommandQueue> queue;
static id<MTLComputePipelineState> pipes[7];
static const unsigned group_size[7][2]={{16,16},{16,16},{32,8},{8,8},{16,16},{32,8},{8,8}};
static uint32_t rng=1;
static float random01(void){rng=rng*1664525u+1013904223u;return (rng>>8)*(1.f/16777216.f);}
static id<MTLTexture> texture(unsigned w,unsigned h,MTLPixelFormat fmt,unsigned channels,int half,int kind){
 MTLTextureDescriptor *d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:fmt width:w height:h mipmapped:NO];
 d.storageMode=MTLStorageModeShared;d.usage=MTLTextureUsageShaderRead|MTLTextureUsageShaderWrite;
 id<MTLTexture> t=[dev newTextureWithDescriptor:d];if(!t)abort();
 size_t n=(size_t)w*h*channels;void *data=calloc(n,half?2:4);
 for(size_t i=0;i<n;i++){
  float v=kind==1?(random01()-.5f)*3:kind==2?random01():random01()*4;
  if(kind==4)v=0;
  if(kind==0&&i%97==0)v=100;
  if(kind==0&&i%101==0)v=-.1;
  if(kind==0&&i%103==0)v=NAN;
  if(kind==0&&i%107==0)v=INFINITY;
  if(half)((__fp16 *)data)[i]=v;else((float *)data)[i]=v;
 }
 [t replaceRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:0 withBytes:data bytesPerRow:w*channels*(half?2:4)];free(data);return t;
}
static double dispatch(int tile,id<MTLTexture> __strong *tex,float *params){
 id<MTLCommandBuffer> cb=[queue commandBuffer];id<MTLComputeCommandEncoder> e=[cb computeCommandEncoder];
 [e setComputePipelineState:pipes[tile]];for(int i=0;i<5;i++)[e setTexture:tex[i] atIndex:i];[e setBytes:params length:32 atIndex:0];
 unsigned tw=group_size[tile][0],th=group_size[tile][1];
 MTLSize tg=MTLSizeMake(tw,th,1);unsigned w=tex[0].width,h=tex[0].height;
 if(tile)[e dispatchThreadgroups:MTLSizeMake((w+tw-1)/tw,(h+th-1)/th,1) threadsPerThreadgroup:tg];
 else[e dispatchThreads:MTLSizeMake(w,h,1) threadsPerThreadgroup:tg];
 [e endEncoding];[cb commit];[cb waitUntilCompleted];
 if(cb.status!=MTLCommandBufferStatusCompleted){fprintf(stderr,"GPU: %s\n",cb.error.description.UTF8String);exit(2);}
 return (cb.GPUEndTime-cb.GPUStartTime)*1000;
}
static int compare(unsigned w,unsigned h,unsigned hw,unsigned hh,int reset,int half,int moving){@autoreleasepool{
 MTLPixelFormat color=half?MTLPixelFormatRGBA16Float:MTLPixelFormatRGBA32Float;
 id<MTLTexture> in[5]={texture(w,h,color,4,half,0),texture(w,h,half?MTLPixelFormatRG16Float:MTLPixelFormatRG32Float,2,half,moving?1:4),
  texture(w,h,half?MTLPixelFormatR16Float:MTLPixelFormatR32Float,1,half,moving?2:4),texture(hw,hh,color,4,half,0),nil};
 id<MTLTexture> out[2]={texture(w,h,color,4,half,3),texture(w,h,color,4,half,3)};
 float p[8]={w,h,1.f/w,1.f/h,.1f,reset,1.25f,1.f/64};
 in[4]=out[0];dispatch(0,in,p);
 size_t n=(size_t)w*h*4,bytes=n*(half?2:4);void *a=malloc(bytes),*b=malloc(bytes);
 [out[0] getBytes:a bytesPerRow:w*4*(half?2:4) fromRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:0];
 for(int variant=1;variant<7;variant++){
 in[4]=out[1];dispatch(variant,in,p);
 [out[1] getBytes:b bytesPerRow:w*4*(half?2:4) fromRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:0];
 float worst=0;size_t changed=0;
 for(size_t i=0;i<n;i++){
  float x=half?((__fp16 *)a)[i]:((float *)a)[i],y=half?((__fp16 *)b)[i]:((float *)b)[i];
  if(!isfinite(x)||!isfinite(y)){fprintf(stderr,"nonfinite pixel %zu\n",i);return 3;}
  float diff=fabsf(x-y);if(diff>worst)worst=diff;if(diff)changed++;
 }
 if(memcmp(a,b,bytes)){fprintf(stderr,"variant %d differs: %zu pixels, %g\n",variant,changed,worst);return 4;}
 }
 printf("%ux%u history %ux%u reset%d fp%d moving%d: six variants match\n",w,h,hw,hh,reset,half?16:32,moving);
 free(a);free(b);return 0;
}}
int main(int argc,char **argv){@autoreleasepool{
 dev=MTLCreateSystemDefaultDevice();if(!dev)return 77;queue=[dev newCommandQueue];
 for(int i=0;i<7;i++){
  NSError *err=nil;MTLCompileOptions *o=[MTLCompileOptions new];o.mathMode=MTLMathModeSafe;
  NSString *prefix=[NSString stringWithFormat:@"#define TAA_TILED 1\n#define TAA_TILE_W %u\n#define TAA_TILE_H %u\n#define TAA_TILE_SOA %d\n",group_size[i][0],group_size[i][1],i>=4];
  NSString *s=i?[prefix stringByAppendingString:@(g_resolve_src)]:@(g_resolve_src);
  id<MTLLibrary> l=[dev newLibraryWithSource:s options:o error:&err];id<MTLFunction> fn=[l newFunctionWithName:@"taa_resolve"];
  pipes[i]=fn?[dev newComputePipelineStateWithFunction:fn error:&err]:nil;
  if(!pipes[i]){fprintf(stderr,"compile: %s\n",err.description.UTF8String);return 1;}
 }
 const unsigned sizes[][2]={{1,1},{7,3},{16,16},{17,9},{64,36},{127,71},{128,72},{320,180}};
 for(unsigned i=0;i<sizeof sizes/sizeof *sizes;i++)for(int reset=0;reset<2;reset++)for(int half=0;half<2;half++)for(int moving=0;moving<2;moving++){
  unsigned w=sizes[i][0],h=sizes[i][1];int r=compare(w,h,i%2?w+13:w,i%2?h+7:h,reset,half,moving);if(r)return r;
 }
 puts("384 reference comparisons passed");
 if(argc==2&&!strcmp(argv[1],"--bench")){
  unsigned w=3840,h=2160;id<MTLTexture> in[5]={texture(w,h,MTLPixelFormatRGBA16Float,4,1,3),texture(w,h,MTLPixelFormatRG16Float,2,1,1),
   texture(w,h,MTLPixelFormatR16Float,1,1,2),texture(w,h,MTLPixelFormatRGBA16Float,4,1,3),texture(w,h,MTLPixelFormatRGBA16Float,4,1,3)};
  float p[8]={w,h,1.f/w,1.f/h,.1f,0,1.25f,1.f/64};double sum[7]={0};
  for(int k=0;k<28;k++)for(int tile=0;tile<7;tile++){double ms=dispatch(tile,in,p);if(k>=4)sum[tile]+=ms;}
  for(int i=0;i<7;i++)printf("4K variant%d %ux%u soa%d: %.3f ms\n",i,group_size[i][0],group_size[i][1],i>=4,sum[i]/24);
 }
 return 0;
}}
