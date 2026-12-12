#include "spotlight_jpeg.h"
#include <algorithm>
#include <esp_heap_caps.h>
#if __has_include("../third_party/stb_image.h")
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_NO_SIMD
#define STBI_NO_THREAD_LOCALS
#define STBI_MAX_DIMENSIONS 1024
#define STBI_MALLOC(n) heap_caps_malloc((n),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)
#define STBI_REALLOC(p,n) heap_caps_realloc((p),(n),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)
#define STBI_FREE(p) heap_caps_free(p)
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include "../third_party/stb_image.h"
#endif
namespace ui::spotlightDisplay {
bool decodeExtraJpeg(LGFX_Sprite& dest,const uint8_t* data,size_t n,const char*& reason){
#if __has_include("../third_party/stb_image.h")
 if(!data||n>96u*1024u){reason="invalid input size";return false;}
 int w=0,h=0,c=0;
 unsigned char* rgb=stbi_load_from_memory(data,int(n),&w,&h,&c,3);
 if(!rgb){reason=stbi_failure_reason();if(!reason)reason="stb_image failed";return false;}
 const int dw=dest.width(),dh=dest.height();
 if(w<1||h<1||w>1024||h>1024||dw<1||dw>240||dh<1||dh>240){stbi_image_free(rgb);reason="invalid decoded dimensions";return false;}
 int tw=dw,th=std::max(1,h*dw/w);
 if(th>dh){th=dh;tw=std::max(1,w*dh/h);}
 const int ox=(dw-tw)/2,oy=(dh-th)/2;
 uint16_t row[240];
 for(int y=0;y<th;++y){
   const unsigned sy=std::min(h-1,(2*y+1)*h/(2*th));
   for(int x=0;x<tw;++x){const unsigned sx=std::min(w-1,(2*x+1)*w/(2*tw));const auto* p=rgb+3u*(sy*unsigned(w)+sx);row[x]=uint16_t(((p[0]>>3)<<11)|((p[1]>>2)<<5)|(p[2]>>3));}
   dest.pushImage(ox,oy+y,tw,1,reinterpret_cast<const lgfx::rgb565_t*>(row));
 }
 stbi_image_free(rgb);reason="stb_image";return true;
#else
 (void)dest;(void)data;(void)n;reason="stb_image.h not installed";return false;
#endif
}
}
