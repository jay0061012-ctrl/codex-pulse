// Deterministic layout and input replay. The app's own clipped test windows
// render into memory. No desktop interaction, account or real conversation.
#include "../app.hpp"
#include "fixture.hpp"
#include <objidl.h>
#include <gdiplus.h>
#include <psapi.h>
#include <chrono>
#include <cstdio>
#include <tuple>
#include <map>
#include <random>
#include <stdexcept>

#pragma comment(lib,"psapi.lib")
namespace pulse {
using namespace ui;
namespace {
using Clock = std::chrono::steady_clock;
struct Times {
    std::vector<double> samples;
    void record(Clock::time_point start){
        samples.push_back(std::chrono::duration<double,std::milli>(Clock::now()-start).count());
    }
    void report(const char* name){
        std::sort(samples.begin(),samples.end());
        auto q=[&](double p){ return samples[size_t((samples.size()-1)*p)]; };
        std::printf("%s | n=%zu p50=%.3f p95=%.3f p99=%.3f max=%.3f ms\n",
            name,samples.size(),q(.5),q(.95),q(.99),q(1));
    }
};
void require(bool ok, const char* what){ if(!ok)throw std::runtime_error(what); }
bool has(const Canvas& c, const S& s){
    return std::any_of(c.ops.begin(),c.ops.end(),[&](const Op& o){
        return o.kind==Op::Label&&o.str==s;
    });
}
struct Resources {
    DWORD handles=0, gdi=0, user=0;
    int64_t bytes=0;
    Resources(){
        auto h=GetCurrentProcess();
        require(GetProcessHandleCount(h,&handles)!=FALSE,"GetProcessHandleCount");
        gdi=GetGuiResources(h,GR_GDIOBJECTS);user=GetGuiResources(h,GR_USEROBJECTS);
        PROCESS_MEMORY_COUNTERS_EX counters{};
        require(GetProcessMemoryInfo(h,reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),sizeof(counters))!=FALSE,"GetProcessMemoryInfo");
        bytes=counters.PrivateUsage;
    }
};
constexpr double scales[]={1.,1.25,1.5,1.75,2.,2.25,2.5,3.};
const SideUsage A{L"alpha",{1781960,1386726,60800,23000},{83544,65760,2756,123},36,86300,258400};
const SideUsage B{L"beta",{86700000,86599112,569182,308},{10110,133,29,0},1680,10139,128000};
const SideUsage empty{L"empty"};
const SideUsage lots{L"large",{1234567890123LL,1123456789012LL,345678912,5000},{700000,0,1,0},
    1234567,700001,1000000};
const SideUsage input{L"input",{1000000,1000000,0,0},{1000000,1000000,0,0},1,1000000,1000000};
const SideUsage output{L"output",{0,0,98765,111},{0,0,123,12},5,0,0};
const SideUsage* const cases[]={&A,&B,&lots,&input,&output,&empty,nullptr};

void layouts(){
    // Independent oracle uses actual glyph widths, including commas, at the
    // font size that will be painted. The integer width is in device pixels.
    std::map<std::tuple<S,double,bool>,double> widths;
    Times t;
    int count=0, bad=0;
    for(auto dpi:scales)for(int w=150;w<=224;w++)for(auto data:cases)for(bool expanded:{false,true}){
        const double width=std::nearbyint(w*dpi)/dpi;
        Canvas c;
        const auto start=Clock::now();
        sideCard(c,data,width,expanded);
        t.record(start);
        ++count;
        require(c.width==width&&c.height>0&&c.height<=(expanded?320:44),"popup dimensions");
        require(c.hits.size()==1&&c.hits[0].action==(expanded?CloseSide:ExpandSide),"wrong popup action");
        if(data&&data->Requests){
            require(has(c,num(data->Sum.Total())),"missing exact token count");
            if(expanded)require(has(c,num(data->Sum.Cached))&&has(c,num(data->Sum.Uncached()))&&
                has(c,num(data->Sum.Output))&&has(c,num(data->Requests))&&has(c,num(data->Last.Total())),"incomplete detail");
        }else if(data){
            require(has(c,L"0")&&has(c,L"tokens")&&(!expanded||has(c,L"尚无用量记录")),"known empty side");
        }else require(!has(c,L"0")&&!has(c,L"tokens"),"unresolved tab masqueraded as zero");
        for(const auto& o:c.ops)if(o.kind==Op::Label){
            auto [key,fresh]=widths.emplace(std::make_tuple(o.str,o.size,o.bold),0.);
            if(fresh)key->second=measure(o.str,o.size,o.bold);
            if(o.b.x<0||o.b.y<0||o.b.x+o.b.w>width+.01||o.b.y+o.b.h>c.height+.01||
                key->second>o.b.w+.5||o.size<10){
                if(++bad<=3)std::printf("overflow | w=%.2f h=%.2f label width=%.2f available=%.2f font=%.2f\n",
                    width,c.height,key->second,o.b.w,o.size);
            }
        }
    }
    t.report("layout");
    std::printf("layout | %d layouts, %d clipped or undersized labels\n",count,bad);
    require(!bad,"side label fit");
}
void rings(){
    int n=0;
    for(double dpi:scales)for(int size:{16,19,22,26,32})for(auto data:cases)for(bool hot:{false,true}){
        int pixels=int(std::nearbyint(size*dpi));
        Canvas c;
        sideRing(c,data,pixels/dpi,hot);
        Image img;
        render(img,pixels,pixels,dpi,c);
        int opaque=0;
        for(int y=0;y<pixels;++y)for(int x=0;x<pixels;++x){
            const auto alpha=img.pixels[y*pixels+x]>>24;
            if(!alpha)continue;
            const auto r=std::hypot(x+.5-pixels/2.,y+.5-pixels/2.);
            require(r<=6.5*dpi+1.5&&r>=4.0*dpi-1.5,"ring backing, text or halo");
            if(alpha>128)++opaque;
        }
        require(opaque>int(22*dpi*dpi),"invisible ring");
        ++n;
    }
    std::printf("raster | %d transparent rings at 8 scales\n",n);
}
}

struct AppTest {
    App a{true};
    AppTest(){
        a.createWindows();a.view=std::make_shared<View>(fixture(nowMs(),0));
        a.host=a.mini.hwnd;a.hostPid=GetCurrentProcessId();
    }
    void replay(int count){
        const unsigned seed=0x304051;
        std::mt19937 rng(seed);
        int clipped=0, lower=0, stale=0, misclicks=0;
        Times frames;
        Resources warm;
        for(int i=0;i<count+64;i++){
            const auto dpi=scales[i%std::size(scales)];
            auto px=[=](int n){return int(std::nearbyint(n*dpi));};
            const int w=150+int(rng()%330),left=i%2?-px(900):px(480);
            const int top=px(620);
            const int room=(i%4)?280:44+int(rng()%64);
            a.dpi=dpi;
            a.lastFrame={left-px(700),top-px(room+56),left+px(w),top+px(100)};
            a.sideSlot={bounds(left,top,px(w),px(98)),bounds(left+px(64),top+px(60),px(32),px(32))};
            const bool below=(i/int(std::size(scales)))%3==2;
            if(below){
                a.lastFrame.top=top-px(47);
                a.lastFrame.bottom=a.sideSlot.body.bottom+2*px(8)+px(room);
                if(i>=64)++lower;
            }
            const auto b=a.sideSlot.bounds;
            const POINT at{(b.left+b.right)/2,(b.top+b.bottom)/2};
            const auto& current=(i&1)?A:B;
            const auto& next=(i&1)?B:A;
            a.setSideData(current);
            auto inspect=[&](int id){a.inspectAt(id,at,{},b,a.lastFrame);};
            auto& ui=a.card.layout;
            const auto start=Clock::now();
            // Use the hover state machine's monotonic input without sleeping.
            a.hover.Update(0,5,false);
            inspect(0);
            require(a.shown==5&&!a.sideClicked&&has(ui.content,num(current.Sum.Total())),"hover did not identify the side");
            if(i%3==0){
                const auto p=MAKELPARAM(px(15),px(15));
                SendMessageW(a.card.hwnd,WM_LBUTTONDOWN,MK_LBUTTON,p);
                require(ui.pressed==0,"press in preview row");
                SendMessageW(a.card.hwnd,WM_LBUTTONUP,0,p);
            }else inspect(5);
            if(i>=64)frames.record(start);
            const auto r=a.card.region;
            require(a.shown==5&&a.sideClicked&&!a.open&&has(ui.content,num(current.Sum.Output)),"side expansion failed");
            require(r.left>=left&&r.right<=a.sideSlot.body.right&&r.top>=a.lastFrame.top&&r.bottom<=a.lastFrame.bottom&&
                    (below?r.top>=a.sideSlot.body.bottom+px(8):r.bottom<=top-px(8))&&width(r)<=px(224),
                    "detail escaped column");
            if(ui.limit>0){
                ++clipped;
                SendMessageW(a.card.hwnd,WM_MOUSEWHEEL,MAKEWPARAM(0,-WHEEL_DELTA),0);
                require(ui.scroll>0,"short window cannot scroll");
            }
            if(i%4==1){
                const auto p=MAKELPARAM(width(r)-px(16),px(18));
                SendMessageW(a.card.hwnd,WM_LBUTTONDOWN,MK_LBUTTON,p);
                require(ui.pressed>=0,"press in close button");
                a.setSideData(next);
                if(ui.pressed>=0||has(ui.content,num(current.Sum.Total())))++stale;
                SendMessageW(a.card.hwnd,WM_LBUTTONUP,0,p);
            }else if(i%4==2){
                a.setSideData({});
                if(has(ui.content,num(current.Sum.Total())))++stale;
            }else if(i%4==3){
                inspect(5);inspect(0);
                if(a.shown||!a.sideDismissed)++misclicks;
            }else{
                a.setSideData(next);inspect(0);
                if(ui.scroll||has(ui.content,num(current.Sum.Total())))++stale;
            }
            a.resetHover();a.presentSide({});
            require(!a.shown&&!a.sideData&&!a.sideClicked&&ui.pressed<0&&!a.card.buffer.image.external&&
                !IsWindowVisible(a.card.hwnd)&&GetForegroundWindow()!=a.card.hwnd,"side cleanup");
            if(i==63)warm=Resources{};
        }
        Resources final;
        frames.report("hover-and-expand");
        std::printf("input | seed=%u rounds=%d warmup=64 below=%d clipped=%d stale=%d misclicks=%d handles=%ld gdi=%ld user=%ld private-delta=%.2f MiB\n",
            seed,count,lower,clipped,stale,misclicks,long(final.handles)-long(warm.handles),
            long(final.gdi)-long(warm.gdi),long(final.user)-long(warm.user),(final.bytes-warm.bytes)/1048576.);
        require(!misclicks&&!stale,"stale card or press survived tab change");
        require(final.handles<=warm.handles+4&&final.gdi<=warm.gdi+1&&final.user<=warm.user+1,"native resources grew");
    }
};
}
int main(int argc,char** argv){
    if(FAILED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)))return 1;
    Gdiplus::GdiplusStartupInput startup;
    ULONG_PTR token{};
    if(Gdiplus::GdiplusStartup(&token,&startup,nullptr)!=Gdiplus::Ok)return 2;
    int errors=0;
    auto run=[&](auto test){try{test();}catch(const std::exception& e){std::printf("FAIL | %s\n",e.what());++errors;}};
    run([]{pulse::rings();});
    run([]{pulse::layouts();});
    run([&]{pulse::AppTest t;t.replay(argc>1?std::clamp(std::atoi(argv[1]),1,100000):2000);});
    Gdiplus::GdiplusShutdown(token);CoUninitialize();
    if(!errors)std::puts("PASS | side layout, rendered ring, short windows, native input and tab replacement");
    return errors?1:0;
}
