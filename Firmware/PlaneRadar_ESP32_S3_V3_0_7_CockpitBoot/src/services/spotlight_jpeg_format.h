#pragma once
#include <stddef.h>
#include <stdint.h>
namespace services::spotlight {
#if __has_include("../third_party/stb_image.h")
constexpr bool kExtraJpegDecoder=true;
#else
constexpr bool kExtraJpegDecoder=false;
#endif
struct JpegInfo { uint16_t width=0,height=0; uint8_t sof=0,precision=0,components=0; size_t length=0; const char* error="invalid JPEG structure"; };
// Parse marker segments and entropy-coded scans (stuffed FF00, restart markers).
// EOI need not be the last byte of the HTTP body. Return exact JPEG length.
inline JpegInfo inspectJpeg(const uint8_t* p,size_t n){
 JpegInfo f;
 if(!p||n<4||p[0]!=0xff||p[1]!=0xd8){f.error="missing SOI";return f;}
 size_t i=2; bool scan=false,hasScan=false;
 while(i<n){
  if(scan){while(i<n&&p[i]!=0xff)++i;if(i==n)break;}
  if(p[i++]!=0xff)return f;
  while(i<n&&p[i]==0xff)++i;
  if(i==n)break;
  const uint8_t m=p[i++];
  if(scan&&(m==0||(m>=0xd0&&m<=0xd7)))continue;
  scan=false;
  if(m==0xd9){
   if(!hasScan||!f.sof){f.error="missing SOF/SOS";return f;}
   f.length=i; f.error=nullptr;return f;
  }
  if(m==0||m==0xd8||(m>=0xd0&&m<=0xd7))return f;
  if(m==1)continue;
  if(i+2>n)break;
  const size_t l=(size_t(p[i])<<8)|p[i+1];
  if(l<2||l>n-i){f.error="invalid marker length";return f;}
  if(m>=0xc0&&m<=0xcf&&m!=0xc4&&m!=0xc8&&m!=0xcc){
   if(f.sof||l<8)return f;
   f.sof=m; f.precision=p[i+2]; f.height=(uint16_t(p[i+3])<<8)|p[i+4];f.width=(uint16_t(p[i+5])<<8)|p[i+6];f.components=p[i+7];
   if(!f.width||!f.height||f.width>1024||f.height>1024){f.error="dimensions outside 1..1024";return f;}
   if(!f.components||l!=size_t(8+3*f.components)){f.error="invalid SOF length";return f;}
  }
  if(m==0xda){if(!f.sof||l<6)return f;scan=true;hasScan=true;}
  i+=l;
 }
 f.error="missing EOI / truncated JPEG";return f;
}
}
