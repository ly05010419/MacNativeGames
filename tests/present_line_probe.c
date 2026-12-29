#include <stdio.h>
#include "../shared/third_party/d2r_gfx/gfx/nvn/nvn_present_line.h"
#define T (1.0/120)
static int run(nvn_line *l,double w,int r,int n){int k=0;for(int i=0;i<n;i++)k+=nvn_line_note(l,w,r,2,T);return k;}
#define OK(c) do{if(!(c)){printf("line %d: %s\n",__LINE__,#c);return 1;}}while(0)
int main(void){
 {nvn_line l={0};OK(run(&l,0.016,2,6000)==0);OK(run(&l,0.022,2,6000)==0);}            /* short enough: never moves */
 {nvn_line l={0};OK(run(&l,0.030,2,59)==0);OK(run(&l,0.030,2,1)==1);}                  /* long for a second: one move */
 {nvn_line l={0};OK(run(&l,0.045,2,9)==0);OK(run(&l,0.045,2,1)==1);}                   /* very long: soon */
 {nvn_line l={0};int m=0;for(int s=0;s<100;s++){m+=run(&l,0.030,2,30);m+=run(&l,0.015,2,1);}OK(m==0);}   /* one short wait a while: keeps its room */
 {nvn_line l={0};double w=0.076;int m=0;for(int i=0;i<6000;i++)if(nvn_line_note(&l,w,2,2,T)){w-=T;m++;}OK(m==7);OK(w>T+0.005&&w<2*T+0.0061);}   /* 76 ms comes down and stops with room */
 {nvn_line l={0};OK(run(&l,0.030,2,60)==1);OK(nvn_line_note(&l,0.030,3,2,T)==0);OK(l.need==8);OK(run(&l,0.030,2,470)==0);OK(run(&l,0.030,2,10)==1);}   /* a late picture after a move */
 {nvn_line l={0};int m=0;for(int i=0;i<36000;i++){int k=nvn_line_note(&l,0.030,m&&l.since==2?3:2,2,T);m+=k;}OK(m<=13);OK(l.need<=NVN_LINE_GROUPS_MAX);}   /* always late after one: about one a minute, not one a second */
 {nvn_line l={0};OK(run(&l,0.030,3,60)==1);OK(l.need==1);}                             /* late without a move before it: nothing to learn */
 {nvn_line l={0};OK(run(&l,0.030,2,60)==1);OK(run(&l,0.030,3,1)==0);OK(run(&l,0.030,2,60)==0);OK(run(&l,0.052,2,70)>=1);}   /* from loading: careful, one shorter wait, then 52 ms: still soon */
 {nvn_line l={0};OK(run(&l,0.030,2,60)==1);OK(run(&l,0.030,16,1)==0);OK(l.need==1);}   /* a hitch after a move: nothing to learn */
 {nvn_line l={.quick=NVN_LINE_QUICK};double q[4]={0.057,0.057,0.057,0.057};int m=0,moves=0;for(int i=0;i<89;i++){int k=nvn_line_note(&l,q[0],2,2,T);for(int j=0;j<3;j++)q[j]=q[j+1];m+=k;moves+=k>0;if(k)q[3]-=k*T;}
  OK(m==4);OK(moves==1);OK(q[3]>2*T+NVN_LINE_ROOM-0.0001);}   /* 57 ms after a return, three pictures already under way: four refreshes, once */
 {nvn_line l={.quick=NVN_LINE_QUICK};OK(run(&l,0.030,2,90)==0);OK(run(&l,0.030,2,60)==1);}   /* 30 ms: nothing to spare at once, then as before */
 {nvn_line l={.quick=NVN_LINE_QUICK};int m=0;for(int i=0;i<80;i++)m+=nvn_line_note(&l,i%4==2?0.020:0.057,2,2,T);OK(m==0);}   /* one short wait among them: no move */
 puts("ok");return 0;}
