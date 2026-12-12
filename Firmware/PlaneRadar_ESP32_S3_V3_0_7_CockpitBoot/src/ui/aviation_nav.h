#pragma once
#include <cstdint>
namespace ui::aviation {
enum class Screen : uint8_t { Boot, Clock, Main, Radar, Spotlight, History, Stats, ClockSettings, System, Weather, Settings, WeatherSettings, CarouselSettings };
constexpr Screen entries[]={Screen::Clock,Screen::Radar,Screen::Spotlight,Screen::History,Screen::Stats,Screen::Settings};
constexpr Screen settingsEntries[]={Screen::ClockSettings,Screen::WeatherSettings,Screen::CarouselSettings,Screen::System};
constexpr int instrumentCount=5;
constexpr unsigned rotationSeconds[]={10,20,30,60};
constexpr bool instrumentScreen(Screen s){return s==Screen::Clock||s==Screen::Weather;}
constexpr int entryCount=sizeof(entries)/sizeof(entries[0]);
constexpr int wrap(int index,int steps,int count){return (index+steps%count+count)%count;}
constexpr bool radarScreen(Screen s){return s==Screen::Radar||s==Screen::Spotlight||s==Screen::History;}
constexpr Screen backFrom(Screen s){return s==Screen::ClockSettings||s==Screen::WeatherSettings||s==Screen::CarouselSettings||s==Screen::System?Screen::Settings:s==Screen::Main||instrumentScreen(s)||s==Screen::Boot?Screen::Clock:Screen::Main;}
constexpr float hourAngle(int h,int m,int s){return 30.f*(h%12+m/60.f+s/3600.f);}
constexpr float minuteAngle(int m,int s){return 6.f*(m+s/60.f);}
}
