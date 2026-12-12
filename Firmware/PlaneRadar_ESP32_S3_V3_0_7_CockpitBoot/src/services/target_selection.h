#pragma once
#include <cstddef>
#include <cstring>
namespace services::spotlight::targetSelection {
// Candidates are sorted by ICAO24; use identity, never snapshot array order.
// A missing selection resumes in the requested direction at its sorted neighbor.
template<class Candidate> int choose(const Candidate* c,size_t n,const char* hex,int steps){
 if(!n)return -1;
 size_t pos=0;while(pos<n&&strcmp(c[pos].hex,hex)<0)++pos;
 const bool exact=pos<n&&strcmp(c[pos].hex,hex)==0;
 if(!steps)return exact?int(pos):(*hex?-1:0);
 const int count=int(n);
 int base=int(pos);
 if(!exact&&steps>0)--base;
 const int delta=steps%count;
 return ((base+delta)%count+count)%count;
}
}
