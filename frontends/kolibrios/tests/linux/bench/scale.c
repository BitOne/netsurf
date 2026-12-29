#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include "html/media_scale.h"
static double at(const uint8_t*p,int st,int w,int h,double x,double y){x=fmax(0,fmin(x,w-1));y=fmax(0,fmin(y,h-1));int a=x,b=y,c=a+1<w?a+1:a,d=b+1<h?b+1:b;x-=a;y-=b;return (p[b*st+a]*(1-x)+p[b*st+c]*x)*(1-y)+(p[d*st+a]*(1-x)+p[d*st+c]*x)*y;}
static double now(void){struct timespec t;clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t);return t.tv_sec*1e3+t.tv_nsec/1e6;}
int main(void){struct media_scaler*s=0;srand(3);double worst=0;int bad=0;
for(int n=0;n<300;n++){int w=2+rand()%200,h=2+rand()%150,W=2+rand()%400,H=2+rand()%300;if(n%5==0)W=w,H=h;if(n%7==0)W&=~15,W+=16;int cw=(w+1)/2,ch=(h+1)/2,hd=rand()&1,full=rand()&1;
uint8_t*y=malloc(w*h),*u=malloc(cw*ch),*v=malloc(cw*ch);int fx=rand()%5,fy=rand()%5;for(int i=0;i<w*h;i++)y[i]=n%3?((i%w)*fx+(i/w)*fy+16)%220:rand();for(int i=0;i<cw*ch;i++){u[i]=n%3?128+(i%cw)%60-(i/cw)%50:n;v[i]=n%3?100+(i%cw)%50:255-n%200;}
uint32_t*o;posix_memalign((void**)&o,16,(size_t)W*H*4+64);memset(o,0,W*H*4);uint32_t*e=o+W*H;for(int i=0;i<16;i++)e[i]=0xdeadbeef;
struct media_planes in={{y,u,v},{w,cw,cw},w,h,hd,full};if(!media_scale(&s,&in,o,W,H))return 1;
for(int i=0;i<16;i++)if(e[i]!=0xdeadbeef)bad++;
if(n%3){double k[2][4]={{1.402,.344136,.714136,1.772},{1.5748,.187324,.468124,1.8556}};double ky=full?1:255./219,kc=full?1:255./224;
for(int j=0;j<H;j++)for(int i=0;i<W;i++){double Y=(at(y,w,w,h,(i+.5)*w/W-.5,(j+.5)*h/H-.5)-(full?0:16))*ky;if(Y<0)Y=0;int cy=(int)((long long)j*h/H)/2;double U=at(u+cy*cw,cw,cw,1,(i/2+.5)*cw/((W+1)/2)-.5,0)-128,V=at(v+cy*cw,cw,cw,1,(i/2+.5)*cw/((W+1)/2)-.5,0)-128;U*=kc;V*=kc;
double r[3]={Y+V*k[hd][0],Y-U*k[hd][1]-V*k[hd][2],Y+U*k[hd][3]};for(int c=0;c<3;c++){double q=fmax(0,fmin(255,r[c]));double d=fabs(q-((o[j*W+i]>>(8*c))&255));if(d>worst){worst=d;printf("%d: %dx%d to %dx%d at %d,%d colour %d: %.2f\n",n,w,h,W,H,i,j,c,d);}}if(o[j*W+i]>>24!=255)bad++;}}
free(y);free(u);free(v);free(o);}
printf("worst %.2f bad %d\n",worst,bad);
int sizes[][4]={{640,360,800,450},{640,360,640,360},{854,480,800,450},{640,360,982,552},{426,240,800,450}};
for(int z=0;z<5;z++){int w=sizes[z][0],h=sizes[z][1],W=sizes[z][2],H=sizes[z][3];uint8_t*y=malloc(w*h*2);for(int i=0;i<w*h*2;i++)y[i]=rand();uint32_t*o;posix_memalign((void**)&o,16,W*H*4);struct media_planes in={{y,y,y},{w,w/2,w/2},w,h,0,0};media_scale(&s,&in,o,W,H);double t=now();for(int i=0;i<300;i++)media_scale(&s,&in,o,W,H);printf("%dx%d to %dx%d: %.2f ms per second of video\n",w,h,W,H,(now()-t)/10);}
media_scaler_destroy(s);return 0;}
