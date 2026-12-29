#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "utils/bidi.h"
int main(int n,char**v){FILE*f=fopen(v[1],"r");static char line[65536];int ok=0,bad=0;while(fgets(line,sizeof line,f)){if(line[0]=='#'||line[0]=='\n')continue;char*p[5];int k=0;for(char*s=strtok(line,";\n");s&&k<5;s=strtok(NULL,";\n"))p[k++]=s;uint32_t t[1000];uint8_t l[1000];size_t c=0;char*e=p[0];while(*e){char*q;t[c++]=strtoul(e,&q,16);if(q==e){c--;break;}e=q;while(*e==' ')e++;}int b=bidi_find_levels(t,c,atoi(p[1]),l);int good=b==atoi(p[2]);uint8_t kl[1000];size_t ki[1000],kn=0,or[1000];e=p[3];for(size_t i=0;i<c;i++){if(*e=='x'){e++;}else{int w=strtol(e,&e,10);if(w!=l[i])good=0;kl[kn]=l[i];ki[kn++]=i;}while(*e==' ')e++;}bidi_order(kl,kn,or);if(k>4){e=p[4];for(size_t i=0;i<kn;i++)if(strtoul(e,&e,10)!=ki[or[i]])good=0;}if(good)ok++;else if(bad++<5)printf("bad %s;%s;%s;%s\n",p[0],p[1],p[2],p[3]);}printf("ok %d bad %d\n",ok,bad);}
