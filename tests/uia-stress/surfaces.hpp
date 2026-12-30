#pragma once

// The UIA host only supplies rectangles. Test children remain attached to
// our own invisible clipped window and may never be activated or focused.
#include "../../app.hpp"
#include "../fixture.hpp"
#include <objidl.h>
#include <gdiplus.h>
#include <cstdio>
#include <cstdlib>

namespace pulse {
struct AppTest {
    struct Runtime {
        Gdiplus::GdiplusStartupInput input;
        ULONG_PTR token{};
        Runtime(){
            if(FAILED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)) ||
               Gdiplus::GdiplusStartup(&token,&input,nullptr)!=Gdiplus::Ok)std::exit(25);
        }
        ~Runtime(){Gdiplus::GdiplusShutdown(token);CoUninitialize();}
    } runtime;
    App a{true};
    int frames{}, expansions{}, below{}, stale{}, mismatch{};
    AppTest(){
        a.createWindows();
        a.view=std::make_shared<View>(fixture(ui::nowMs(),0));
        a.host=a.mini.hwnd;
        a.hostPid=GetCurrentProcessId();
        a.bar=std::make_unique<InlineControl>([](HWND,UINT,POINT,int){},true);
    }
    static bool matches(HWND h,const RECT& want){
        if(IsRectEmpty(&want))return !h;
        RECT actual{};DWORD pid{};
        return h&&GetWindowThreadProcessId(h,&pid)&&pid==GetCurrentProcessId()&&!IsWindowVisible(h)&&
               GetWindowRect(h,&actual)&&EqualRect(&actual,&want);
    }
    int project(double dpi,RECT area,RECT left,int pitch,const SideSlot& right){
        ++frames;
        // Mirror the synthetic host on our own clipped parent. Pass the
        // same measurement origin to the two independent render threads.
        if(!EqualRect(&a.lastFrame,&area)){
            DWORD owner{};
            if(!GetWindowThreadProcessId(a.host,&owner)||owner!=GetCurrentProcessId()||IsWindowVisible(a.host)||
               !SetWindowPos(a.host,nullptr,area.left,area.top,area.right-area.left,area.bottom-area.top,
                             SWP_NOZORDER|SWP_NOACTIVATE|SWP_HIDEWINDOW))std::exit(26);
        }
        a.dpi=dpi;a.lastFrame=area;
        if(IsRectEmpty(&left))a.presentInline({});
        else a.presentInline(InlineSlot{left,pitch},&area);
        a.presentSide(right,&area);
        MSG m{};
        while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){TranslateMessage(&m);DispatchMessageW(&m);}
        // The two independent child threads can need another frame.
        int bits=matches(a.bar->Handle(),left)?0:1024;
        if(!matches(a.sideBar?a.sideBar->Handle():nullptr,right.bounds))bits|=2048;
        return bits;
    }
    bool label(int64_t value)const{
        for(const auto& op:a.card.layout.content.ops)
            if(op.kind==ui::Op::Label&&op.str==ui::num(value))return true;
        return false;
    }
    bool show(const SideUsage& data){
        ++expansions;
        auto b=a.sideSlot.bounds;
        const POINT p{(b.left+b.right)/2,(b.top+b.bottom)/2};
        a.setSideData(data);a.inspectAt(5,p,{},b,a.lastFrame);
        const auto& body=a.sideSlot.body;
        const auto& r=a.card.region;
        if(r.top>body.bottom)++below;
        const bool ok=a.shown==5&&a.sideClicked&&!a.open&&label(data.Sum.Total())&&label(data.Sum.Output)&&
            r.left>=body.left&&r.right<=body.right&&(r.bottom<body.top||r.top>body.bottom)&&
            r.bottom<=a.lastFrame.bottom&&r.top>=a.lastFrame.top&&
            !IsWindowVisible(a.card.hwnd)&&GetForegroundWindow()!=a.card.hwnd;
        if(!ok)++mismatch;
        return ok;
    }
    bool expand(){
        if(IsRectEmpty(&a.sideSlot.bounds))return !a.sideData&&!a.shown;
        const SideUsage old{L"old",{1781960,1386726,60800,23000},{83544,65760,2756,123},36,86300,258400};
        const SideUsage fresh{L"fresh",{900,810,200,40},{900,810,200,40},1,1100,128000};
        bool good=show(old);
        a.setSideData(fresh);
        if(a.shown||label(old.Sum.Total())||a.sideClicked){++stale;good=false;}
        if(!show(fresh)||label(old.Sum.Total()))good=false;
        a.setSideData({});a.resetHover();
        return good&&!a.shown&&!a.sideData;
    }
    ~AppTest(){
        a.resetHover();a.presentSide({});a.presentInline({});
        std::fprintf(stderr,"surfaces frames=%d expansions=%d below=%d stale=%d mismatch=%d\n",
                     frames,expansions,below,stale,mismatch);
    }
};
} // namespace pulse
