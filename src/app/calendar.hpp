#pragma once
#include <cstdint>

namespace far {
struct Calendar {
    int day=1, month=1, year=2026, hour=12, minute=0;
    int monthLength() const {
        const int days[]={31,28+(year%4==0),31,30,31,30,31,31,30,31,30,31};
        return month>=1 && month<=12 ? days[month-1] : 0;
    }
    uint32_t ordinal() const {
        if(year<2024 || year>2099 || day<1 || day>monthLength() ||
           hour<0 || hour>23 || minute<0 || minute>59) return 0;
        int y=year-1;
        Calendar tmp=*this;
        int d=day;
        while(--tmp.month) d+=tmp.monthLength();
        return 365*y+y/4-y/100+y/400+d;
    }
    void step(int field,int delta) {
        auto cycle=[&](int &v,int a,int b){
            v+=delta;
            if(v>b) v=a;
            else if(v<a) v=b;
        };
        if(field==0) cycle(day,1,monthLength());
        if(field==1) cycle(month,1,12);
        if(field==2) cycle(year,2024,2099);
        if(field==3) cycle(hour,0,23);
        if(field==4) cycle(minute,0,59);
        if(day>monthLength()) day=monthLength();
    }
};
}
