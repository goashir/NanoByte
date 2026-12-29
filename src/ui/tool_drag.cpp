#include "controls.h"

namespace toolDrag {
bool active=false;
static bool toolbar=false;
static POINT start{},cursor{};
static float offsets[8]{},initial[8]{},goal[8]{};
static ULONGLONG changed=0,started=0;
float lift=0;

void begin(HWND w,int index,int x,int y,bool top){
    movingTool=index;
    toolbar=top;
    start=cursor={x,y};
    SetCapture(w);
}
bool lifted(int index,bool top){
    return active&&toolbar==top&&movingTool==index;
}
int delta(bool top){
    return top?cursor.x-start.x:cursor.y-start.y;
}
int shift(int index,bool top){
    return int(std::round(offsets[index]*px(top?36:60)));
}
void tick(HWND w){
    float t=animations?std::min(1.f,float(GetTickCount64()-changed)/145.f):1.f;
    float remain=(1-t)*(1-t)*(1-t);
    for(int i=0;i<8;i++) offsets[i]=goal[i]+(initial[i]-goal[i])*remain;
    float a=animations?std::min(1.f,float(GetTickCount64()-started)/120.f):1.f;
    lift=1-(1-a)*(1-a);
    if(t>=1&&a>=1) KillTimer(w,timer);
    InvalidateRect(w,nullptr,FALSE);
}
void move(HWND w,int x,int y){
    cursor={x,y};
    if(!active&&abs(x-start.x)+abs(y-start.y)<px(4)) return;
    if(!active){
        started=GetTickCount64();
        lift=animations?0.f:1.f;
        if(animations&&!SetTimer(w,timer,15,nullptr)) lift=1;
    }
    active=true;
    int id=toolTarget(x,y);
    int target=id>=100&&id<108?id-100:-1;
    if(target!=dropTool){
        dropTool=target;
        changed=GetTickCount64();
        bool enabled=status[order[movingTool]]==2;
        for(int i=0;i<8;i++){
            initial[i]=offsets[i];
            goal[i]=0;
            if(target<0||(status[order[target]]==2)!=enabled||(status[order[i]]==2)!=enabled) continue;
            if(i>movingTool&&i<=target) goal[i]=-1;
            if(i<movingTool&&i>=target) goal[i]=1;
        }
        if(!animations||!SetTimer(w,timer,15,nullptr)) std::copy_n(goal,8,offsets);
    }
    InvalidateRect(w,nullptr,FALSE);
}
void cancel(HWND w){
    if(movingTool<0) return;
    KillTimer(w,timer);
    active=false;
    lift=0;
    movingTool=dropTool=-1;
    std::fill_n(offsets,8,0.f);
    InvalidateRect(w,nullptr,FALSE);
}
}
