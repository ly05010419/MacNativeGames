#include <assert.h>
#include <stdio.h>
#include "switch_left_fallback.h"
int main(void) {
 SwitchLeftFallback s={0};float x=0,y=0;
 uint64_t t=1000000000ULL;
 switch_left_feed(&s,2336,4064,t);
 assert(!switch_left_get(&s,0,0,t,&x,&y));
 switch_left_feed(&s,2336,4064,t+199000000);
 assert(!switch_left_get(&s,0,0,t+199000000,&x,&y));
 switch_left_feed(&s,2336,4064,t+200000000);
 assert(switch_left_get(&s,0,0,t+200000000,&x,&y));
 assert(y>0.98f && x>0.13f && x<0.15f);
 switch_left_feed(&s,2048,2048,t+220000000);
 assert(switch_left_get(&s,0,0,t+220000000,&x,&y) && x==0 && y==0);
 assert(!switch_left_get(&s,0,0,t+471000000,&x,&y));
 switch_left_feed(&s,2048,4095,t+500000000);
 assert(!switch_left_get(&s,0,0.9f,t+500000000,&x,&y));
 assert(!s.active);
 s=(SwitchLeftFallback){0};
 switch_left_feed(&s,2100,2070,t);
 assert(!switch_left_get(&s,0,0,t,&x,&y));
 switch_left_feed(&s,2100,2070,t+300000000);
 assert(!switch_left_get(&s,0,0,t+300000000,&x,&y));
 switch_left_feed(&s,0,2048,t+400000000);
 assert(!switch_left_get(&s,0,0,t+400000000,&x,&y));
 switch_left_feed(&s,0,2048,t+600000000);
 assert(switch_left_get(&s,0,0,t+600000000,&x,&y) && x==-1 && y==0);
 switch_left_feed(&s,4095,2048,t+620000000);
 assert(switch_left_get(&s,0,0,t+620000000,&x,&y) && x==1 && y==0);
 switch_left_feed(&s,4096,2048,t+630000000);
 assert(!switch_left_get(&s,0,0,t+630000000,&x,&y));
 /* A genuine pad: native agrees with a full raw push, so raw is never used. */
 s=(SwitchLeftFallback){0};
 for(int i=0;i<=15;i++){
  switch_left_feed(&s,4095,2048,t+i*20000000ULL);
  assert(!switch_left_get(&s,0.9f,0.05f,t+i*20000000ULL,&x,&y));
 }
 assert(!s.active && !s.confirmed);
 /* An opposed reading shorter than the delay, then agreement: native kept. */
 s=(SwitchLeftFallback){0};
 switch_left_feed(&s,2048,4095,t);
 assert(!switch_left_get(&s,-0.7f,-0.7f,t,&x,&y));
 switch_left_feed(&s,2048,4095,t+100000000);
 assert(!switch_left_get(&s,0,0.95f,t+100000000,&x,&y));
 switch_left_feed(&s,2048,4095,t+300000000);
 assert(!switch_left_get(&s,0,0.95f,t+300000000,&x,&y) && !s.confirmed);
 /* Betop Kunpeng 20 Elite, NS mode over USB (2026-12-05): raw pushed up to 4095 while
    GameController flickers between zero and left-down. */
 s=(SwitchLeftFallback){0};
 for(int i=0;i<10;i++){
  switch_left_feed(&s,2048,4095,t+i*20000000ULL);
  assert(!switch_left_get(&s,i&1?0:-0.7f,i&1?0:-0.7f,t+i*20000000ULL,&x,&y));
 }
 switch_left_feed(&s,2048,4095,t+200000000);
 assert(switch_left_get(&s,-0.7f,-0.7f,t+200000000,&x,&y) && x==0 && y==1 && s.confirmed);
 /* Confirmed: raw stays even when the wrong native reading happens to point the same way. */
 switch_left_feed(&s,16,16,t+220000000);
 assert(switch_left_get(&s,-0.7f,-0.7f,t+220000000,&x,&y) && x<-0.99f && y<-0.99f);
 switch_left_feed(&s,4095,2048,t+240000000);
 assert(switch_left_get(&s,0,0,t+240000000,&x,&y) && x==1 && y==0);
 switch_left_feed(&s,2048,2048,t+260000000);
 assert(switch_left_get(&s,0,0,t+260000000,&x,&y) && x==0 && y==0);
 /* Stale raw input releases the stick but the controller stays confirmed. */
 assert(!switch_left_get(&s,0,0,t+600000000,&x,&y) && s.confirmed);
 switch_left_feed(&s,4095,2048,t+620000000);
 assert(switch_left_get(&s,-0.7f,-0.7f,t+620000000,&x,&y) && x==1);
 /* Kunpeng 20 Elite through its receiver (2026-12-06): native shrunk to about 0.01. */
 s=(SwitchLeftFallback){0};
 switch_left_feed(&s,16,1392,t);
 assert(!switch_left_get(&s,-0.01f,-0.01f,t,&x,&y));
 switch_left_feed(&s,16,1392,t+200000000);
 assert(switch_left_get(&s,-0.01f,-0.01f,t+200000000,&x,&y) && x<-0.99f && s.confirmed);
 /* A genuine pad near the centre: small native, small raw, native kept. */
 s=(SwitchLeftFallback){0};
 switch_left_feed(&s,2300,2048,t); assert(!switch_left_get(&s,0.1f,0,t,&x,&y));
 switch_left_feed(&s,2300,2048,t+300000000); assert(!switch_left_get(&s,0.1f,0,t+300000000,&x,&y) && !s.active);
 puts("PASS: captured forward movement, activation delay, centering, stale release, native priority, drift rejection, both extremes, malformed data, garbled native axes, shrunk native axes");
}
