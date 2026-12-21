#include "../app.hpp"
#include "fixture.hpp"
#include <objidl.h>
#include <gdiplus.h>
#include <psapi.h>
#include <iostream>
#include <filesystem>
#include <stdexcept>
#include <cstdio>
#pragma comment(lib,"psapi.lib")
namespace pulse {
using namespace ui;
namespace {
void check(bool ok,const char* context){
    if(!ok)throw std::runtime_error(context);
}
void pump(DWORD ms){
    const auto end=GetTickCount64()+ms;
    do{
        MSG m{};
        while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){TranslateMessage(&m);DispatchMessageW(&m);}
        Sleep(4);
    }while(GetTickCount64()<end);
}
void memory(const char* stage,Pane* active=nullptr){
    pump(370);
    if(active)active->releaseIdle();
    for(int i=0;i<3;i++){
        pump(170);
        PROCESS_MEMORY_COUNTERS_EX2 info{};info.cb=sizeof(info);
        check(GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&info),sizeof(info))!=0,"metrics");
        constexpr double MB=1024.*1024.;
        std::printf("MEM | %s | %.2f %.2f %.2f | %lu GDI objects\n",stage,info.WorkingSetSize/MB,info.PrivateUsage/MB,info.PrivateWorkingSetSize/MB,
                    GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS));
    }
}
LPARAM center(const Box& b,double dpi){return MAKELPARAM(int((b.x+b.w*.5)*dpi),int((b.y+b.h*.5)*dpi));}
int find(const Layout& lay,Action act,int arg=0){
    for(int i=0;i<int(lay.frame.hits.size());i++)if(lay.frame.hits[i].action==act&&lay.frame.hits[i].arg==arg)return i;
    throw std::runtime_error("missing action");
}
void save(const Pane& p,const S& target){
    if(target.empty())return;
    Image i;i.w=p.buffer.image.w;i.h=p.buffer.image.h;
    i.pixels.assign(p.buffer.image.external,p.buffer.image.external+size_t(i.w)*i.h);
    check(savePng(i,target),"save image");
}
}
struct AppTest {
    App a{true};
    explicit AppTest(bool real=false){
        a.createWindows();a.dpi=2.5;
        if(!real)a.view=std::make_shared<View>(fixture(nowMs(),128));
    }
    void verifyInvisible(){
        for(auto p:{&a.panel,&a.card,&a.mini,&a.tip,&a.toast}){
            check(!p->visible()&&GetForegroundWindow()!=p->hwnd,"visible test surface");
            check((GetWindowLongW(p->hwnd,GWL_EXSTYLE)&WS_EX_NOACTIVATE)!=0,"activation");
        }
    }
    void dashboard(int page,int height=812){
        auto& l=a.panel.layout;
        a.open=true;a.state.page=page;
        l.content={};l.content.height=body(l.content,*a.view,a.state,nowMs());
        l.dashboard(*a.view,a.state,nowMs(),height);
        a.panel.show(bounds(100,100,int(356*a.dpi),int(height*a.dpi)),a.dpi);
    }
    void click(Pane& p,Action action,int arg=0){
        int i=find(p.layout,action,arg);auto b=p.layout.frame.hits[i].box;
        if(!p.layout.port.contains(b.x+b.w*.5,b.y+b.h*.5)&&b.y>p.layout.port.y+p.layout.port.h){
            p.layout.scrollTo(p.layout.scroll+b.y-p.layout.port.y-5);a.refreshPane(p);
            b=p.layout.frame.hits[i].box;
        }
        auto pos=center(b,p.scale);
        SendMessageW(p.hwnd,WM_LBUTTONDOWN,MK_LBUTTON,pos);
        check(p.layout.pressed==i,"press not captured");
        SendMessageW(p.hwnd,WM_LBUTTONUP,0,pos);
    }
    void effort(bool preview){
        const ModelChoice fixed(L"gpt-6.3-astra",L"max"),chosen(fixed.Model,L"high"),
            changed(fixed.Model,L"low"),other(L"gpt-6.3-sol",L"high"),mode(fixed.Model,L"persistent");
        a.view=std::make_shared<View>(fixture(nowMs(),0));
        auto& v=*a.view;auto& t=v.Current->Route;v.Agents.clear();
        a.guard.Choice=v.Guard=fixed;v.Picker=chosen;
        check(v.PreferenceDiffers(),"unexplained label change must warn");
        EffortGesture action;
        check(EffortGesture::label(L"✓ 高\nMore").compare(L"high")==0&&
            EffortGesture::label(L"Extra high")==L"xhigh"&&EffortGesture::label(L"Max ✓")==L"max"&&
            EffortGesture::label(L"Persistent").empty()&&EffortGesture::label(L"random High").empty(),"labels");
        action.open(fixed,1000);
        check(!action.match(chosen,1050),"opening alone");
        for(auto wrong:{changed,other,mode}){
            action.open(fixed,1000);action.pick(L"high",1100);
            check(!action.match(wrong,1200)&&!action.match(chosen,1300),"unconfirmed option");
        }
        action.open(mode,1000);action.pick(L"high",1100);
        check(!action.match(chosen,1200),"different mode");
        action.open(fixed,1000);action.pick(L"high",1100);
        check(!action.match(chosen,2601),"expired pick");
        action.open(fixed,1000);action.pick(L"high",32000);
        check(!action.match(chosen,32020),"expired popup");
        action.open(fixed,1000);action.pick(L"high",1100);
        check(!action.match(fixed,1150),"old label still visible");
        check(!action.match({chosen.Model,L""},1200),"selector label still incomplete");
        auto selected=action.match(chosen,1300);
        check(selected&&selected->At==1100,"confirmed choice");
        a.manual.observe(chosen,selected);
        a.manual.observe({},std::nullopt);
        a.manual.observe({chosen.Model,L""},std::nullopt);
        v.ManualEffort=a.manual.applies(chosen,fixed);
        check(v.ManualEffort&&!v.PreferenceDiffers()&&v.Guard.Same(fixed)&&a.guard.Choice.Same(fixed),"preference retained");
        check(!a.manual.applies(chosen,other)&&!a.manual.applies(chosen,mode),"other model or mode pin");
        a.history.Add({1000,fixed});a.history.Add({1140,fixed});
        check(a.history.Before(L"old",1050).Same(fixed)&&a.history.Before(L"new",1170).Same(fixed),"prior snapshot");
        a.history.Confirm(L"new",*selected);a.history.Add({1300,chosen});
        v.Before=a.history.Before(L"new",1170);
        check(v.Before.Same(chosen)&&a.history.Before(L"old",1050).Same(fixed),"immediate send");
        t={};t.Applied=t.Context=chosen;t.Response(chosen.Model,1400);
        check(!v.Alert()&&!v.PreferenceDiffers(),"matching turn after manual choice");
        if(preview){a.changePage(7);dashboard(7);save(a.panel,L"manual.png");a.collapse();}
        t.Context=changed;check(v.Alert()&&!v.PreferenceDiffers(),"unexpected actual effort");
        t.Context=mode;check(v.Alert(),"unexpected mode");
        t.Context=chosen;t.Redirected=true;check(v.Alert(),"explicit redirect");
        t.Redirected=false;t.Change=FingerprintChange{chosen.Model,L"fp-old",L"fp-new",1450};
        check(v.FingerprintChanged()&&!v.Alert(),"retain fingerprint hint");t.Change.reset();
        AgentRoute child;child.Current=true;TurnRoute bad;bad.Applied=changed;
        child.Check=RouteCheck(bad,chosen);v.Agents.push_back(child);check(v.Alert(),"agent warning");v.Agents.clear();
        t.Response(other.Model,1500);check(v.Alert(),"unexpected response");
        a.manual.observe(changed,std::nullopt);a.manual.observe(chosen,selected);
        check(!a.manual.applies(chosen,fixed),"stale confirmation");
        a.manual.clear(1600);a.manual.observe(chosen,selected);
        check(!a.manual.applies(chosen,fixed),"changed conversation");
        std::puts("PASS | manual effort, unchanged pin, click-to-send race, session isolation and independent route alerts");
    }
    void interaction(bool preview){
        const int pageFor[]={0,5,2,6,3};
        for(double scale:{1.,1.25,1.5,2.,2.5,3.}){
            a.dpi=scale;
            for(int i=1;i<=4;i++){
                a.showCard(i,bounds(500,800,32,32),false);
                auto& p=a.card;auto& l=p.layout;
                check(!a.open&&a.shown==i&&l.content.height>80,"basic card");
                if(preview&&scale==2.)save(p,L"card-"+std::to_wstring(i)+L".png");
                const int dest=pageFor[i];
                check(find(l,Go,dest)>=0,"expand target");
                if(i==4)check(find(l,Go,7)>=0,"route link");
                SendMessageW(p.hwnd,WM_LBUTTONUP,0,center(l.frame.hits[find(l,Go,dest)].box,scale));
                check(!a.open,"stray release");
                l.scrollTo(l.limit);a.refreshPane(p);
                const auto pos=center(l.frame.hits[find(l,Go,dest)].box,scale);
                SendMessageW(p.hwnd,WM_LBUTTONDOWN,MK_LBUTTON,pos);
                a.recoverPress(true);check(a.mouseDown(),"short release should not cancel");
                a.recoverPress(true);check(!a.mouseDown()&&!a.open,"lost button-up recovery");
                SendMessageW(p.hwnd,WM_LBUTTONDOWN,MK_LBUTTON,pos);
                SendMessageW(p.hwnd,WM_CANCELMODE,0,0);SendMessageW(p.hwnd,WM_LBUTTONUP,0,pos);
                check(!a.open,"cancelled press");
                click(p,Go,dest);check(a.open&&a.state.page==dest&&!a.shown,"expand page");
                a.collapse();
            }
        }
        a.dpi=2;
        for(int i=0;i<=7;i++){
            a.changePage(i);dashboard(i);
            auto& l=a.panel.layout;check(l.content.height>10,"empty page");
            if(preview)save(a.panel,L"page-"+std::to_wstring(i)+L".png");
            check(l.cycle(1),"keyboard nav");a.refreshPane(a.panel);
            if(l.limit>0){a.key(a.panel,VK_END);check(l.scroll==l.limit,"keyboard scroll");}
            a.key(a.panel,VK_ESCAPE);check(i? a.state.page==0:!a.open,"Esc behavior");
        }
        a.changePage(7);dashboard(7,450);click(a.panel,FilterAgent,3);
        check(a.state.filter==3,"agent pending");dashboard(7,450);
        click(a.panel,FilterAgent,1);dashboard(7,450);
        click(a.panel,AgentPage,1);check(a.state.agentPage==1,"pagination");
        a.changePage(6);dashboard(6,450);click(a.panel,ToggleTrend);check(a.state.trend,"trend");
        dashboard(6,450);click(a.panel,SwitchWeek,1);check(a.state.previous,"previous week");
        a.changePage(0);dashboard(0,450);
        check(!a.state.trend&&!a.state.previous,"trend reset");
        click(a.panel,Pin);check(a.state.pinned,"pin");
        click(a.panel,Collapse);check(!a.open,"collapse");
        effort(preview);
        verifyInvisible();
        std::puts("PASS | 24 native card expansion paths, stray/cancel, 8 pages, pin, filters, pagination, trend, keyboard and focus");
    }
    // Opt-in only. The UIA scanner is read-only. The DirectComposition
    // child always targets the hidden empty-clipped window of this process.
    void integrated(){
        a.view=std::make_shared<View>();
        a.locate(GetForegroundWindow());check(a.host!=nullptr,"no desktop");
        a.tracker=std::make_unique<ModelTracker>();
        a.feed=std::make_unique<Feed>(a.home,a.panel.hwnd,App::dataReady);
        a.bar=std::make_unique<InlineControl>([](HWND,UINT,POINT,int){},true);
        auto poll=[&]{
            a.tracker->Follow(a.host,a.hostPid,scaleOf(a.host),false,true);
            a.feed->request({a.host,a.hostPid,a.revision,false,false,a.draft,a.route,a.view,{}});
        };
        poll();
        for(int i=0;i<100&&!a.view->Current;i++){pump(100);if(i%5==4)poll();}
        check(bool(a.view->Current),"no matched local conversation");
        auto latest=a.tracker->Selection(a.host);
        std::printf("Live model selector readable=%d; matched=%d; read errors=%d\n",latest.has_value(),!!a.view->Current,a.view->Errors);
        a.dpi=2.5;
        Canvas c;strip(c,*a.view,98,32,26,0,true,nowMs());render(a.icons,245,80,a.dpi,c);
        a.bar->Present(a.mini.hwnd,GetCurrentProcessId(),bounds(250,150,245,80),65,a.dpi,a.icons.pixels.data(),a.icons.pixels.size()*4);
        pump(600);check(a.bar->Handle()&&!IsWindowVisible(a.bar->Handle()),"isolated DComp strip");
        memory("inline");
        for(int i=1;i<=4;i++){poll();pump(130);a.showCard(i,bounds(500,1400,65,80),false);memory(i==1?"speed":i==2?"usage":i==3?"quota":"context",&a.card);}
        a.resetHover();dashboard(0);memory("dashboard",&a.panel);
        dashboard(7);memory("routing",&a.panel);
        a.collapse();pump(800);memory("compact");
        verifyInvisible();
        std::puts("PASS | read-only foreground data and isolated native window memory");
    }
};
}
int main(int argc,char** argv){
    if(FAILED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)))return 1;
    Gdiplus::GdiplusStartupInput g;ULONG_PTR token{};
    if(Gdiplus::GdiplusStartup(&token,&g,nullptr)!=Gdiplus::Ok)return 2;
    int rc=0;
    try{
        const bool real=argc==2&&std::string(argv[1])=="--live-metrics";
        pulse::AppTest test(real);
        if(real)test.integrated();
        else test.interaction(argc==2&&std::string(argv[1])=="--preview");
    }catch(const std::exception& e){std::cerr<<"FAIL | "<<e.what()<<'\n';rc=1;}
    Gdiplus::GdiplusShutdown(token);CoUninitialize();return rc;
}
