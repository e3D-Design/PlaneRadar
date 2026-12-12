#include "instrument_menu.h"
#include "menu_surface.h"
#include "radar_range.h"
#include "radar_visual.h"
#include "zoom_math.h"
#include "../services/spotlight.h"
#include "../services/flight_history.h"
#include <Arduino.h>
#include <lgfx/v1/lgfx_fonts.hpp>
#include <algorithm>
#include <cstdio>
#include <cstring>
namespace ui::instrumentMenu {
namespace {
enum Item { Zoom, Mode, Target, Spotlight, History, HistoryColor, HistoryScope, Brightness, Runways, Units, Exit, Count };
const char* names[]={"Reichweite","Radaransicht","Flugzeugauswahl","Spotlight-Automatik","Flugspuren","Spurenfarbe","Spurenauswahl","Kartenhelligkeit","Landebahnen","Entfernungseinheit","Zurueck"};
constexpr Item radarItems[]={Zoom,Mode,Target,Spotlight,Brightness,Runways,Units,Exit};
constexpr Item historyItems[]={History,HistoryColor,HistoryScope,Target,Zoom,Exit};
bool historyMenu=false;
int count(){return historyMenu?sizeof(historyItems)/sizeof(historyItems[0]):sizeof(radarItems)/sizeof(radarItems[0]);}
Item at(int index){return historyMenu?historyItems[index]:radarItems[index];}
constexpr unsigned historyMinutes[]={0,1,3,5,10};
const char* modes[]={"Standard","Radar","Satellit","Hybrid"};
bool opened=false, editing=false;
int cursor=0, draft=0;
Item selected=Zoom;

int wrap(int v,int n){return ((v%n)+n)%n;}
void value(int item,char* out,size_t n){
  switch(item){
    case Zoom: radar::formatRing3Label(out,n,editing&&selected==item?draft*0.5f:radar::rangeCurrent().ring3_km,false);break;
    case Mode: snprintf(out,n,"%s",modes[editing&&selected==item?draft:visual::mode()]);break;
    case Target: snprintf(out,n,"%s","START");break;
    case Spotlight: snprintf(out,n,"%s",services::spotlight::settings().enabled?"EIN":"AUS");break;
    case History: {const unsigned m=editing&&selected==item?historyMinutes[draft]:services::history::minutes();if(m)snprintf(out,n,"%u min",m);else snprintf(out,n,"AUS");break;}
    case HistoryColor: snprintf(out,n,"%s",services::history::colored()?"Hoehe":"Phosphor");break;
    case HistoryScope: snprintf(out,n,"%s",services::history::selectedOnly()?"Nur Ziel":"Alle");break;
    case Brightness: snprintf(out,n,"%u %%",unsigned(editing&&selected==item?draft:visual::brightness()));break;
    case Runways: snprintf(out,n,"%s",radar::showRunways()?"EIN":"AUS");break;
    case Units: snprintf(out,n,"%s",radar::useMiles()?"mi":"km");break;
    default: snprintf(out,n,"OK");break;
  }
}
}
bool active(){return opened;}
void open(bool history){opened=true;editing=false;historyMenu=history;cursor=0;selected=at(cursor);services::spotlight::returnToRadar();Serial.println("MENU open");}
void close(){if(opened)Serial.println("MENU close");opened=false;editing=false;}
void back(){if(editing){editing=false;}else close();}
void poll(){}
void turn(int steps){if(!opened||!steps)return;
  if(!editing){cursor=wrap(cursor+steps,count());selected=at(cursor);return;}
  if(selected==Zoom)draft=radar::zoomClamp(draft+steps);
  else if(selected==Mode)draft=wrap(draft+steps,4);
  else if(selected==History)draft=wrap(draft+steps,5);
  else if(selected==Brightness)draft=std::max(10,std::min(100,draft+5*steps));
}
void click(){if(!opened)return;
  if(editing){
    if(selected==Zoom)radar::rangeSetKm(draft*0.5f);
    else if(selected==Mode){const char v[]={char('0'+draft),0};visual::save(v,nullptr,nullptr);}
    else if(selected==History)services::history::setMinutes(historyMinutes[draft]);
    else if(selected==Brightness){char v[5];snprintf(v,sizeof(v),"%d",draft);visual::save(nullptr,nullptr,v);}
    editing=false;return;
  }
  switch(selected){
    case Zoom: draft=radar::rangeTicks();editing=true;break;
    case Mode: draft=visual::mode();editing=true;break;
    case Brightness: draft=visual::brightness();editing=true;break;
    case History: draft=0;for(int i=0;i<5;++i)if(historyMinutes[i]==services::history::minutes())draft=i;editing=true;break;
    case HistoryColor: services::history::setColored(!services::history::colored());break;
    case HistoryScope: services::history::setSelectedOnly(!services::history::selectedOnly());break;
    case Target: close();services::spotlight::enterManual();break;
    case Spotlight: services::spotlight::toggle();break;
    case Runways: radar::saveRunwaysFromPortal(radar::showRunways()?"":"T");break;
    case Units: radar::saveMilesFromPortal(radar::useMiles()?"":"T");break;
    case Exit: close();break;
    default:break;
  }
}
void draw(LGFX_Sprite& f){
 char v[40];value(selected,v,sizeof(v));
 const bool toggle=selected==Spotlight||selected==HistoryColor||selected==HistoryScope||selected==Runways||selected==Units;
 const char* action=editing?"KLICK: SPEICHERN":toggle?"KLICK: UMSCHALTEN":selected==Target?"KLICK: START":selected==Exit?"KLICK: ZURUECK":"KLICK: AENDERN";
 menuSurface::draw(f,historyMenu?"FLUGSPUREN":"RADAR MENUE",{names[at(wrap(cursor-1,count()))],""},{names[selected],v},{names[at(wrap(cursor+1,count()))],""},cursor,count(),editing,nullptr,action);
}
}
