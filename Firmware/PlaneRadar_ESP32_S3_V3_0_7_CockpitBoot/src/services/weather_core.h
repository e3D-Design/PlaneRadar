#pragma once
#include <cstdint>
#include <cmath>
#include <cstring>
namespace services::weather {
constexpr uint32_t intervalMs=900000, retryMs=60000;
struct Day {char date[11]{}; float high=NAN,low=NAN,rain=NAN;int code=-1;};
struct Data {bool valid=false; double lat=0,lon=0;uint32_t received=0;char observed[17]{};float temp=NAN,humidity=NAN,pressure=NAN,wind=NAN,direction=NAN,gust=NAN,trend=NAN;int code=-1;Day days[7];};
inline bool sameLocation(double a,double b,double c,double d){return std::fabs(a-c)<0.00001&&std::fabs(b-d)<0.00001;}
inline bool due(uint32_t now,uint32_t last,bool attempted,bool success){return !attempted||uint32_t(now-last)>=(success?intervalMs:retryMs);}
inline const char* compass(float degrees){static const char* names[]={"N","NO","O","SO","S","SW","W","NW"};if(!std::isfinite(degrees)||degrees<0||degrees>360)return "--";return names[int((degrees+22.5f)/45.f)%8];}
inline const char* condition(int code){if(code==0)return "Klar";if(code==1||code==2)return "Teilweise bewoelkt";if(code==3)return "Bedeckt";if(code==45||code==48)return "Nebel";if(code>=51&&code<=57)return "Nieselregen";if(code>=61&&code<=67)return "Regen";if((code>=71&&code<=77)||code==85||code==86)return "Schnee";if(code>=80&&code<=82)return "Schauer";if(code>=95&&code<=99)return "Gewitter";return "Unbekannt";}
inline int category(int code){if(code==0)return 0;if(code>=1&&code<=3)return 1;if(code==45||code==48)return 2;if((code>=71&&code<=77)||code==85||code==86)return 4;if(code>=95&&code<=99)return 5;if((code>=51&&code<=67)||(code>=80&&code<=82))return 3;return -1;}
}
