#include "tracker.hpp"
#ifdef PULSE_TEST_SURFACES
#include "surfaces.hpp"
#endif
#include <cmath>
#include <iostream>
#include <sstream>
#include <string>
#include <chrono>
#include <algorithm>
using namespace pulse;
using namespace std::chrono;
using std::string;
using std::to_string;

namespace {
bool has(const RECT& r) { return r.left < r.right && r.top < r.bottom; }
bool closeRect(const RECT& a,const RECT& b) {
    return std::abs(a.left-b.left)<=2 && std::abs(a.top-b.top)<=2 &&
           std::abs(a.right-b.right)<=2 && std::abs(a.bottom-b.bottom)<=2;
}
bool inside(const RECT& a,const RECT& b) {
    return has(a)&&has(b)&&a.left>=b.left-1&&a.top>=b.top-1&&a.right<=b.right+1&&a.bottom<=b.bottom+1;
}
string coords(const RECT& r) {
    return has(r)?to_string(r.left)+","+to_string(r.top)+","+to_string(r.right)+","+to_string(r.bottom):"-";
}
struct Column { RECT body{}, edit{}, picker{}, access{}; };
std::istream& operator>>(std::istream& in,Column& c) {
    for (RECT* r : {&c.body,&c.edit,&c.picker,&c.access}) in>>r->left>>r->top>>r->right>>r->bottom;
    return in;
}
struct Case {
    string name;
    int expected{}, label{}, native{}, active{}, hold{}, timeout{}, burst{};
    Column left,right,duplicate;
};
struct GeometrySample {
    int mask{}, faults{};
    RECT strip{},ring{},body{},picker{},tab{};
    int pitch{},model{};
    string detail() const {
        return "L="+coords(body)+" P="+coords(picker)+" M="+to_string(model)+" four="+coords(strip)+
               " pitch="+to_string(pitch)+" R="+coords(tab)+" one="+coords(ring);
    }
};
GeometrySample read(ModelTracker& tracker,HWND hwnd,DWORD pid,double dpi,const Case& c) {
    ComposerLayout l;SideSlot s;
    auto d=tracker.Follow(hwnd,pid,dpi,c.native!=0,c.active!=0,&l,&s);
    auto strip=d?l.Place(*d,dpi):std::optional<InlineSlot>{};
    auto picker=tracker.PickerBounds(hwnd);
    auto choice=tracker.Selection(hwnd);
    GeometrySample a;
    a.mask=(strip?1:0)+(has(s.bounds)?2:0);
    a.body=l.body;a.picker=l.picker;a.tab=s.body;
    a.strip=strip?strip->bounds:RECT{};a.ring=s.bounds;a.pitch=strip?strip->pitch:0;
    a.model=!choice?0:choice->Choice.Model==L"gpt-6.3-astra"?1:choice->Choice.Model==L"gpt-6.2-sol"?2:3;
    const auto& L=c.left;const auto& R=c.right;
    if(a.mask!=c.expected) a.faults|=1;
    if(has(l.body)&&!closeRect(l.body,L.body)) a.faults|=2;
    if(has(l.picker)&&!closeRect(l.picker,L.picker)) a.faults|=4;
    if(strip&&(!inside(a.strip,L.body)||a.pitch<8||a.pitch>26||a.strip.left<L.access.right-1||
       a.strip.right>L.picker.left+1||a.strip.top<L.edit.bottom-1||
       std::abs((a.strip.top+a.strip.bottom)-(L.picker.top+L.picker.bottom))>6*dpi)) a.faults|=8;
    if(has(s.body)&&!closeRect(s.body,R.body)) a.faults|=16;
    if(has(a.ring)&&(!inside(a.ring,R.body)||!closeRect(s.body,R.body)||a.ring.left<R.access.right-1||
       a.ring.right>R.picker.left+1-(c.native?int(std::floor((R.picker.bottom-R.picker.top)*26./28.)):0)||
       a.ring.top<R.edit.bottom-1||a.ring.right-a.ring.left!=a.ring.bottom-a.ring.top||
       a.ring.right-a.ring.left<16*dpi-1||a.ring.right-a.ring.left>32*dpi+1||
       std::abs((a.ring.top+a.ring.bottom)-(R.picker.top+R.picker.bottom))>4)) a.faults|=32;
    if((c.label!=a.model)||(bool(picker)!=has(L.picker))||(picker&&!closeRect(*picker,L.picker))) a.faults|=64;
    if(!has(L.body)&&(l.CanProbe(dpi)||has(l.body)||d||choice||picker)) a.faults|=128;
    if(has(L.body)&&!has(L.picker)&&L.body.bottom-L.edit.bottom<30*dpi&&l.CanProbe(dpi)) a.faults|=256;
    if((c.expected&1)&&(!closeRect(l.editor,L.edit)||!closeRect(l.body,L.body)||!closeRect(l.picker,L.picker)))a.faults|=512;
    return a;
}
}
int wmain(int argc,wchar_t** argv) {
    if(argc!=4)return 10;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HWND wnd=(HWND)_wtoi64(argv[1]);DWORD pid{};
    if(!wnd||!GetWindowThreadProcessId(wnd,&pid)||pid!=DWORD(_wtol(argv[2]))||
       GetPropW(wnd,L"PulseSyntheticWorkerTest")!=(HANDLE)_wtoi64(argv[3])||
       !(GetWindowLongPtrW(wnd,GWL_EXSTYLE)&WS_EX_NOACTIVATE))return 11;
    const double dpi=GetDpiForWindow(wnd)/96.;
    if(!(dpi>0))return 12;
#ifdef PULSE_TEST_SURFACES
    pulse::AppTest app;
#endif
    ModelTracker tracker;
    string line;
    while(std::getline(std::cin,line)) {
        Case c;std::istringstream cmd(line);
        if(!(cmd>>c.name>>c.expected>>c.label>>c.native>>c.active>>c.hold>>c.timeout>>c.burst>>c.left>>c.right))return 13;
        if(GetPropW(wnd,L"PulseSyntheticWorkerTest")!=(HANDLE)_wtoi64(argv[3]))return 14;
        int wake = 0;
        if(!(cmd >> c.duplicate >> wake)) return 15;
        if(wake)tracker.Wake();
        auto start=steady_clock::now();
        int now=0,first=-1,lastBad=-1,stable=-1,n=0,miss=0,wrongMain=0,wrongLast=-1,previous=-1;
        GeometrySample v;string changes,lastMismatch;
        for(;;) {
            v=read(tracker,wnd,pid,dpi,c);
#ifdef PULSE_TEST_SURFACES
            RECT area{};
            if(!GetWindowRect(wnd,&area))return 16;
            v.faults|=app.project(dpi,area,v.strip,v.pitch,{v.tab,v.ring});
#endif
            now=int(duration_cast<milliseconds>(steady_clock::now()-start).count());++n;
            if(v.faults) {lastMismatch=v.detail();lastBad=now;++miss;stable=-1;}
            else {if(first<0)first=now;if(stable<0)stable=now;}
            if(has(v.picker)&&((has(c.right.picker)&&closeRect(v.picker,c.right.picker))||
                              (has(c.duplicate.picker)&&closeRect(v.picker,c.duplicate.picker)))){
                ++wrongMain;wrongLast=now;
            }
            int signature=(v.faults<<4)|v.mask;
            if(previous!=signature) {
                if(changes.size()<900) changes+=to_string(now)+"/"+to_string(v.mask)+"/"+to_string(v.faults)+" ";
                previous=signature;
            }
            if(now>=c.timeout||(!c.burst&&stable>=0&&now-stable>=c.hold))break;
            Sleep(10);
        }
        bool ok=stable>=0&&now-stable>=c.hold;
#ifdef PULSE_TEST_SURFACES
        if(ok&&!c.burst&&!app.expand()){ok=false;v.faults|=4096;}
#endif
        std::cout<<c.name<<'\t'<<(c.burst?"BURST":ok?"PASS":"FAIL")<<'\t'<<c.expected<<'\t'<<v.mask<<'\t'<<v.faults
                 <<'\t'<<first<<'\t'<<stable<<'\t'<<lastBad<<'\t'<<now<<'\t'<<n<<'\t'<<miss<<'\t'<<wrongMain<<'\t'<<wrongLast
                 <<'\t'<<dpi<<'\t'<<changes<<'\t'<<v.detail()<<'\t'<<lastMismatch<<std::endl;
    }
    tracker.Dispose();
    return 0;
}
