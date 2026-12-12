#include "../src/ui/boot_render_core.h"
#include "../src/ui/clock_assets.h"
#include <cassert>
#include <vector>
#include <cstdio>
using namespace ui::aviation;
using namespace clockRender;
void ppm(const char* path,const uint16_t* p,int n){FILE* f=fopen(path,"wb");assert(f);fprintf(f,"P6\n%d %d\n255\n",n,n);for(int i=0;i<n*n;++i){uint16_t v=p[i];unsigned char b[]={static_cast<unsigned char>((v>>11)*255/31),static_cast<unsigned char>(((v>>5)&63)*255/63),static_cast<unsigned char>((v&31)*255/31)};fwrite(b,1,3,f);}fclose(f);}
template<size_t N> void test(const uint16_t(&asset)[N],int n,bool night){std::vector<uint16_t> src(n*n),buf(n*n+2,0xbeef);assert(decode(asset,N,src.data(),n*n));auto* out=buf.data()+1;for(unsigned t=0;t<4000;t+=40){if(t<2700)bootRender::brand(out,n,t);else bootRender::dial(out,src.data(),n,t,night);assert(buf.front()==0xbeef&&buf.back()==0xbeef);if(n==240&&!night&&(t==400||t==1200||t==2000||t==3200||t==3520||t==3960)){char path[80];snprintf(path,sizeof(path),"/tmp/boot_%u.ppm",t);ppm(path,out,n);}}
 assert(bootRender::testAngle(2700)==0&&bootRender::testAngle(4000)==360);}
int main(){test(clockAssets::dial240Day,240,false);test(clockAssets::dial360Day,360,false);test(clockAssets::dial240Night,240,true);test(clockAssets::dial360Night,360,true);puts("PASS: 400 boot frames, 240/360 day/night, clock asset decode, guard pixels and phase endpoints.");}
