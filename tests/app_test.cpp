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
    void compactTransition(){
        // Two layouts with the same bottom edge. A saved position from the
        // first would intercept typing and mouse clicks in the second.
        ComposerLayout full{{54,-84,1455,161},{84,-49,1425,51},{1079,70,1389,140}};
        ComposerLayout compact{{54,49,1455,161},{159,70,1175,140},{}};
        a.dpi=2.5;
        const auto dock=ModelTracker::Measure(full.picker,full.body,nullptr,a.dpi,false);
        check(bool(dock),"full composer geometry");
        const auto normal=full.Place(*dock,a.dpi);
        RECT overlap{};
        check(normal && IntersectRect(&overlap,&normal->bounds,&compact.editor),"stale toolbar reproduction");
        a.host=a.mini.hwnd;a.hostPid=GetCurrentProcessId();
        a.bar=std::make_unique<InlineControl>([](HWND,UINT,POINT,int){},true);
        for(int i=0;i<3;i++){
            a.presentInline(normal);
            for(int j=0;j<160&&!a.bar->Handle();++j)pump(10);
            auto child=a.bar->Handle();
            check(child&&GetParent(child)==a.host&&!IsWindowVisible(child),"isolated strip did not recover");
            a.showCard(i+1,normal->bounds,false);
            check(a.shown&&a.card.buffer.image.external,"opened card in fixture");
            // No picker, a slider replacing the picker, or no current UIA
            // frame must all release the entire native child, not just its ink.
            if(i==1)compact.picker={1185,70,1255,140};
            if(i==2)compact={};
            a.presentInline(compact.Place(*dock,a.dpi));
            check(!a.bar->Handle()&&!a.shown&&!a.card.buffer.image.external,"orphan hover or hit region");
            for(int j=0;j<160&&IsWindow(child);++j)pump(10);
            check(!IsWindow(child),"compact input retained mouse target");
        }
        a.bar.reset();a.host=nullptr;a.hostPid=0;
        verifyInvisible();
        std::puts("PASS | compact input dismisses card, releases native hit window and restores inline strip");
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
    static int labels(const Canvas& c,const S& label){
        return static_cast<int>(std::count_if(c.ops.begin(),c.ops.end(),[&](const Op& op){
            return op.kind==Op::Label&&op.str==label;
        }));
    }
    void usageAndQuota(bool preview){
        auto original=a.view;
        a.view=std::make_shared<View>(fixture(nowMs()));
        auto& v=*a.view;
        auto& layout=a.panel.layout;
        const auto& content=layout.content;
        a.changePage(2);dashboard(2);
        check(!a.state.workspaces&&labels(content,L"全部请求"),"default conversation usage");
        click(a.panel,UsageTab,1);dashboard(2);
        check(a.state.workspaces&&a.state.period==UsageMonth&&labels(content,L"当前工作区")&&
              labels(content,L"全部合计")&&labels(content,num(v.Account[UsageMonth].Sum.Total())+L" tokens"),
              "current workspace and account sum");
        if(preview){dashboard(2,604);save(a.panel,L"workspaces.png");}
        for(int i=0;i<8;++i){
            Workspace row{L"D:\\Samples\\Example-"+std::to_wstring(i)};
            row.Usage[UsageAll].Add({100+i,80,12,4});
            v.Account[UsageAll].Add(row.Usage[UsageAll].Sum);
            v.Workspaces.push_back(row);
        }
        click(a.panel,SwitchPeriod,UsageAll);dashboard(2);
        check(a.state.period==UsageAll&&labels(content,L"第 1 / 2 页"),"all workspaces");
        click(a.panel,WorkspacePage,1);dashboard(2);
        check(a.state.workspacePage==1&&labels(content,L"第 2 / 2 页"),"next workspace page");
        click(a.panel,SwitchPeriod,UsageToday);dashboard(2);
        check(a.state.period==UsageToday&&!a.state.workspacePage&&labels(content,num(v.Account[UsageToday].Sum.Total())+L" tokens"),
              "day switch resets pagination");
        click(a.panel,UsageTab,0);dashboard(2);
        check(!a.state.workspaces&&labels(content,L"全部请求"),"return to conversation");

        v.Date=20260103;
        v.QuotaTrend={{20251228,{81}},{20251229,{40}},{20251230,{8}},{20251231,{22}},
                      {20260101,{10,20}},{20260102,{15}},{20260103,{14,65}}};
        v.Forecast->Rate=111.8;v.Forecast->Used=65;
        v.Quota->Values.back().Remaining=35;
        Canvas peek;flyout(peek,v,3,nowMs());
        check(labels(peek,L"79%")&&labels(peek,L"39.3%")&&!labels(peek,L"111.8%"),"natural day on quota card");
        a.changePage(6);dashboard(6);click(a.panel,ToggleTrend);dashboard(6);
        check(labels(content,L"今日消耗 79%")&&labels(content,L"今天  ·  14% + 65%")&&
              labels(content,L"79%")==2&&labels(content,L"39.3%")&&!labels(content,L"111.8%"),
              "split day in chart, matching bar, overview and daily mean");
        check(std::any_of(content.ops.begin(),content.ops.end(),[](const Op& op){
            return op.kind==Op::Rect&&op.bg==Amber&&std::abs(op.b.w-296*.79)<.01;
        }),"79 percent bar width");
        if(preview){layout.scrollTo(190);a.refreshPane(a.panel);save(a.panel,L"quota-reset.png");layout.scrollTo(0);dashboard(6);}
        click(a.panel,SwitchWeek,1);dashboard(6);
        check(labels(content,L"81%")==3&&!labels(content,L"39.3%"),"previous week mean with missing dates");
        v.QuotaTrend={{20251227,{90,45}}};dashboard(6);
        check(labels(content,L"满格 140%")&&labels(content,L"135%")==3&&
              std::any_of(content.ops.begin(),content.ops.end(),[](const Op& op){
                  return op.kind==Op::Rect&&op.bg==Amber&&std::abs(op.b.w-296*135./140)<.01;
              }),"common axis for large measured totals, even when the last day is missing");
        v.Forecast.reset();v.QuotaTrend.clear();dashboard(6);
        check(labels(content,L"这 7 天暂无额度记录"),"no past quota samples");
        a.view=original;
        std::puts("PASS | workspace periods, ranking pagination, reset-day chart, bar, measured mean and missing dates");
    }
    void sidebar(bool preview){
        a.host=a.mini.hwnd;a.hostPid=GetCurrentProcessId();
        a.bar=std::make_unique<InlineControl>([](HWND,UINT,POINT,int){},true);
        const auto& log=*a.view->Current;
        const SideUsage sample{L"side",{1781960,1386726,60800,23000},log.Last,36,log.Context,log.Window};
        const auto total=num(sample.Sum.Total());
        check(total!=num(log.Sum.Total()),"side fixture must differ from primary");
        const InlineSlot main{{1900,1907,2145,1987},26};
        const SideSlot side{{2974,1755,3800,2000},{3156,1905,3236,1985}};
        const RECT screen{0,0,3840,2040};
        const POINT at{3196,1945};
        a.dpi=2.5;
        a.lastFrame=screen;
        a.presentInline(main);a.presentSide(side);
        a.setSideData(sample);a.presentSide(side);
        for(int i=0;i<160&&(!a.bar->Handle()||!a.sideBar->Handle());++i)pump(10);
        const auto left=a.bar->Handle(),right=a.sideBar->Handle();
        check(left&&right&&left!=right&&!IsWindowVisible(left)&&!IsWindowVisible(right),"paired isolated strips");
        check(!a.shown&&a.ring.w==80&&a.ring.h==80,"collapsed side ring");
        if(preview)check(savePng(a.ring,L"side-ring.png"),"side ring PNG");
        // A narrower gap on a higher-DPI monitor can preserve the exact
        // same physical hit box. The 13 DIP glyph must still be rescaled.
        const auto originalPixels=a.ring.pixels;
        a.dpi=3.;a.presentSide(side);
        check(a.ring.pixels!=originalPixels,"same physical bounds, new DPI must repaint ring");
        a.dpi=2.5;a.presentSide(side);
        check(a.ring.pixels==originalPixels,"restore ring after monitor round trip");
        auto inspect=[&](int click,POINT pt){a.inspectAt(click,pt,main.bounds,side.bounds,screen);};
        inspect(0,at);
        check(!a.shown,"passing over ring should not expand");
        pump(HoverState::OpenDelay+20);inspect(0,at);
        auto& ui=a.card.layout;
        check(a.shown==5&&!a.sideClicked&&labels(ui.content,total)&&!labels(ui.content,num(60800))&&
              width(a.card.region)==450&&height(a.card.region)==90,"hover shows only exact total");
        if(preview)save(a.card,L"side-peek.png");
        click(a.card,ExpandSide);
        check(a.shown==5&&!a.open&&labels(ui.content,total)&&!labels(ui.content,num(log.Sum.Total()))&&
              labels(ui.content,num(395234))&&labels(ui.content,num(60800))&&ui.frame.hits.size()==1&&
              !labels(ui.content,L"今日用量")&&!labels(ui.content,L"本月用量"),"exact side details only");
        check(a.card.region.left>=side.body.left&&a.card.region.right<=side.body.right&&
              width(a.card.region)==560&&height(a.card.region)<=430&&
              a.card.region.bottom<side.body.top,"compact card inside composer column");
        if(preview)save(a.card,L"side-card.png");
        const POINT editor{3240,1840};
        inspect(0,editor);check(a.shown==5,"crossing editor to side card");
        a.inspectAt(0,editor,main.bounds,side.bounds,screen,true);
        check(!a.shown,"clicking the editor dismisses the side card");
        inspect(5,at);inspect(0,{3250,1700});
        check(a.shown==5,"bridge to side card");
        inspect(5,at);inspect(0,at);check(!a.shown,"repeated click stays collapsed under cursor");
        inspect(0,{3500,1500});inspect(0,at);pump(HoverState::OpenDelay+20);inspect(0,at);
        check(a.shown==5&&!a.sideClicked&&!labels(ui.content,num(60800)),"peek restored after dismissal");
        inspect(5,at);check(a.shown==5&&labels(ui.content,num(60800)),"expand hovered ring");
        a.presentInline({});check(a.shown==5&&a.sideBar->Handle()==right,"main compact hides only main");
        click(a.card,CloseSide);
        check(!a.shown&&!a.open,"side close stays out of dashboard");
        a.presentInline(main);
        inspect(2,{2000,1945});check(a.shown==2,"back to main");
        auto epoch=a.sideEpoch;
        a.presentSide({});
        check(!a.sideBar->Handle()&&a.shown==2&&!a.sideData&&epoch!=a.sideEpoch,"release right only");
        a.presentSide(side);inspect(5,at);
        check(!labels(ui.content,total)&&a.shown==5,"reopened side cannot reuse last thread");
        a.setSideData(sample);inspect(0,at);check(labels(ui.content,total),"live update");
        a.lastFrame.top=side.body.top-118;
        a.lastFrame.bottom=side.body.bottom+700;
        a.presentSide(side);
        a.showSideCard(side.bounds,a.lastFrame);
        check(a.shown==5&&a.card.region.top>side.body.bottom,"raised side expands below the editor");
        // The child thread recreates its HWND asynchronously after Clear.
        // Dispatch pending creation messages before checking that handle.
        for(int i=0;i<160&&!a.sideBar->Handle();++i)pump(10);
        check(a.sideBar->Handle()&&!IsWindowVisible(a.sideBar->Handle()),"raised side keeps the actual inline control");
        a.lastFrame.bottom=side.body.bottom+40;
        a.presentSide(side);
        check(!a.sideBar->Handle()&&!a.shown&&!a.sideData,"no room releases ring, card and input");
        a.lastFrame=screen;
        a.presentSide(side);a.setSideData(sample);inspect(5,at);
        check(a.shown==5&&a.card.region.bottom<side.body.top,"ring and popup return with space");
        a.presentSide({});check(!a.shown&&!a.card.buffer.image.external,"no orphaned side card");
        a.presentInline({});a.bar.reset();a.sideBar.reset();
        a.host=nullptr;a.hostPid=0;
        for(double scale:{1.,1.25,1.5,2.,2.5,3.}){
            a.dpi=scale;
            const auto px=[=](int v){return int(std::round(v*scale));};
            for(int w:{150,170,179,180,181,200,219,220,221,223,224,225,330,480}){
                a.sideSlot={bounds(-px(w+30),px(510),px(w),px(98)),bounds(-px(95),px(568),px(32),px(32))};
                const auto body=a.sideSlot.body;
                const auto slot=a.sideSlot.bounds;
                const RECT area{-px(600),0,0,px(630)};
                a.setSideData(sample);
                a.sideClicked=true;
                a.showSideCard(slot,area);
                check(a.shown==5&&a.card.region.left>=body.left&&a.card.region.right<=body.right&&
                      a.card.region.bottom<=body.top&&width(a.card.region)<=px(224),"responsive side geometry");
                check(std::abs(ui.port.w-width(a.card.region)/scale)<.01&&labels(ui.content,total),"responsive viewport");
                for(const auto& op:ui.content.ops){
                    check(op.b.x>=0&&op.b.x+op.b.w<=ui.content.width+.01,"horizontal overflow");
                    if(op.kind==Op::Label)
                        check(measure(op.str,op.size,op.bold)<=op.b.w+.5,"side text would be truncated");
                }
                if(preview&&scale==2.&&w==180)save(a.card,L"side-narrow.png");
                RECT shortArea=area;shortArea.top=body.top-px(160);
                a.showSideCard(slot,shortArea);
                check(ui.limit>0&&ui.scrollTo(24),"short window scroll");
                a.refreshPane(a.card);a.setSideData(sample);a.showSideCard(slot,shortArea);
                check(ui.scroll==24,"keep scroll during refresh");
                auto other=sample;other.Id=L"other-side";
                a.setSideData(other);
                check(!ui.scroll&&!a.shown&&!a.sideClicked&&ui.content.ops.empty()&&!a.card.buffer.image.external,
                      "release old surface and scroll on side tab change");
                const auto arrow=[&](const wchar_t* name){
                    return std::any_of(ui.content.ops.begin(),ui.content.ops.end(),[&](const Op& o){
                        return o.kind==Op::Icon&&o.str==name;
                    });
                };
                RECT raised=area;raised.top=body.top-px(47);raised.bottom=body.bottom+px(280);
                a.showSideCard(slot,raised);
                check(a.shown==5&&a.card.region.top>=body.bottom+px(8)&&arrow(L"down"),
                      "raised editor keeps a usable peek below");
                a.showSideCard(slot,area);
                check(a.card.region.bottom<=body.top-px(8)&&arrow(L"up"),"return preview above editor");
                a.sideClicked=true;a.cardStamp=-1;a.showSideCard(slot,raised);
                check(a.card.region.top>=body.bottom+px(8)&&a.card.region.bottom<=raised.bottom&&
                      labels(ui.content,num(other.Sum.Output)), "expanded card below editor");
                raised.bottom=body.bottom+px(60);
                a.showSideCard(slot,raised);
                check(a.shown==5&&ui.limit>0,"exact minimum space below editor");
                --raised.bottom;
                a.showSideCard(slot,raised);
                check(!a.shown&&!a.sideClicked&&!a.card.buffer.image.external,"insufficient space above and below");
            }
        }
        a.resetHover();a.presentSide({});a.dpi=2.5;verifyInvisible();
        Canvas summary;
        for(bool hot:{false,true})for(int size:{16,22,32}){
            summary={};sideRing(summary,&sample,size,hot);
            check(summary.width==size&&summary.height==size,"ring should retain the entire click target");
            double sweep=0;
            for(const auto& op:summary.ops){
                if(op.kind==Op::Arc)sweep+=op.sweep;
                check((op.kind==Op::Arc||op.kind==Op::Ellipse)&&std::abs(op.b.w+op.pen-13.)<.01&&
                      std::abs(op.b.x*2+op.b.w-size)<.01&&std::abs(op.b.y*2+op.b.h-size)<.01&&
                      op.bg==None,"native-size ring must stay centered without backing or miniature text");
            }
            check(std::abs(sweep-360)<.001,"ring composition");
        }
        SideUsage large=sample;large.Sum={42000000,35000000,345678,5000};
        SideUsage huge=large;huge.Sum={1234567890123LL,1123456789012LL,345678912,5000};
        huge.Requests=1234567;huge.Last={720000,450000,10,0};
        SideUsage waiting;
        for(bool details:{false,true})for(int w:{150,160,179,180,181,200,219,220,221,223,224}){
            for(const SideUsage* data:std::array<const SideUsage*,4>{&large,&huge,&waiting,nullptr}){
                summary={};sideCard(summary,data,w,details);
                if(data&&data->Requests)
                    check(labels(summary,num(data->Sum.Total())),"large exact total readable");
                for(const auto& op:summary.ops)if(op.kind==Op::Label){
                    check(measure(op.str,op.size,op.bold)<=op.b.w+.5,"large text truncated");
                    check(op.b.x>=0&&op.b.x+op.b.w<=w+.01&&op.b.y+op.b.h<=summary.height+.1,
                          "long figure outside compact popup");
                }
            }
        }
        std::puts("PASS | two composers, ring toggle, side-only data, release, 84 scaled widths, above/below, scroll and tab switches");
    }
    void interaction(bool preview){
        compactTransition();
        sidebar(preview);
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
        usageAndQuota(preview);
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
        SideSlot liveSide;
        auto poll=[&]{
            a.tracker->Follow(a.host,a.hostPid,scaleOf(a.host),false,true,nullptr,&liveSide);
            a.feed->request({a.host,a.hostPid,a.revision,false,false,a.draft,a.route,a.view,{},
                IsRectEmpty(&liveSide.bounds)?0:a.sideEpoch});
        };
        poll();
        for(int i=0;i<100&&!a.view->Current;i++){pump(100);if(i%5==4)poll();}
        check(bool(a.view->Current),"no matched local conversation");
        poll();
        if(!IsRectEmpty(&liveSide.bounds)){
            for(int i=0;i<32&&!a.sideData;++i){pump(100);if(i%4==3)poll();}
            std::printf("Live split: paired=%d, distinct side usage=%d\n",!IsRectEmpty(&liveSide.bounds),
                a.sideData&&a.sideData->Id!=a.view->Current->Id&&a.sideData->Requests>0);
            if(a.sideData)check(a.sideData->Id!=a.view->Current->Id,"primary shown as side");
        }
        auto latest=a.tracker->Selection(a.host);
        std::printf("Live model selector readable=%d; matched=%d; read errors=%d\n",latest.has_value(),!!a.view->Current,a.view->Errors);
        a.dpi=2.5;
        Canvas c;strip(c,*a.view,98,32,26,0,true,nowMs());render(a.icons,245,80,a.dpi,c);
        a.bar->Present(a.mini.hwnd,GetCurrentProcessId(),bounds(250,150,245,80),65,a.dpi,a.icons.pixels.data(),a.icons.pixels.size()*4);
        if(a.sideData){
            a.sideBar=std::make_unique<InlineControl>([](HWND,UINT,POINT,int){},true,true);
            Canvas ring;sideRing(ring,&*a.sideData,32,false);render(a.ring,80,80,a.dpi,ring);
            a.sideBar->Present(a.mini.hwnd,GetCurrentProcessId(),bounds(550,150,80,80),80,a.dpi,a.ring.pixels.data(),a.ring.pixels.size()*4);
        }
        pump(600);check(a.bar->Handle()&&!IsWindowVisible(a.bar->Handle()),"isolated DComp strip");
        if(a.sideBar)check(a.sideBar->Handle()&&!IsWindowVisible(a.sideBar->Handle()),"isolated ring");
        memory("inline");
        for(int i=1;i<=4;i++){poll();pump(130);a.showCard(i,bounds(500,1400,65,80),false);memory(i==1?"speed":i==2?"usage":i==3?"quota":"context",&a.card);}
        a.resetHover();dashboard(0);memory("dashboard",&a.panel);
        a.state.workspaces=true;dashboard(2);memory("workspaces",&a.panel);
        a.state.trend=true;dashboard(6);memory("quota-chart",&a.panel);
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
