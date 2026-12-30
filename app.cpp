#include "app.hpp"
#include <windowsx.h>
#include <dwmapi.h>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <cmath>
#include <stdexcept>
namespace pulse {
using namespace ui;
namespace {
int64_t tickMs(){return static_cast<int64_t>(GetTickCount64());}
int px(double v){return int(std::nearbyint(v));}
int fit(int n,int a,int b){return std::clamp(n,a,std::max(a,b));}
RECT sideViewport(SideSlot slot,RECT area,double dpi,bool details=false){
    const int gap=px(8*dpi),minimum=px(44*dpi);
    RECT r{std::max(slot.body.left,area.left),area.top+px(48*dpi),
           std::min(slot.body.right,area.right),std::min(area.bottom,slot.body.top)-gap};
    if(width(r)<px(150*dpi)||IsRectEmpty(&slot.bounds)||slot.bounds.left<r.left||
       slot.bounds.right>r.right||slot.bounds.top<area.top||slot.bounds.bottom>area.bottom)return {};
    // A raised composer may have room only below it. Keep preview and
    // details on the same side, with the editor clear in either direction.
    if(height(r)<minimum){
        r.top=std::max(r.top,slot.body.bottom+gap);
        r.bottom=area.bottom-gap;
        if(height(r)<minimum)return {};
    }
    const int w=std::min(px((details?SideDetailWidth:SidePeekWidth)*dpi),width(r));
    r.left=fit((slot.bounds.left+slot.bounds.right-w)/2,r.left,r.right-w);
    r.right=r.left+w;
    return r;
}
HWND notifyWindow=nullptr;
void CALLBACK foreground(HWINEVENTHOOK,DWORD,HWND,LONG,LONG,DWORD,DWORD){
    if(notifyWindow)PostMessageW(notifyWindow,WM_APP+13,0,0);
}
bool viable(HWND h){
    auto r=windowRect(h);
    return h&&IsWindowVisible(h)&&!GetWindow(h,GW_OWNER)&&!InputWindow(h)&&
        (IsIconic(h)||(width(r)>480&&height(r)>320))&&IsHost(windowPid(h));
}
BOOL CALLBACK findHost(HWND h,LPARAM dest){
    if(viable(h)){
        HWND& result=*reinterpret_cast<HWND*>(dest);
        if(!result||!IsIconic(h))result=h;
        if(!IsIconic(h))return FALSE;
    }
    return TRUE;
}
}
App::App(bool isolated):test(isolated),home(dataHome()),dir(isolated?L"":userDirectory(true)+L"\\CodexPulse"),usage(home){}
App::~App(){
    shutdown=true;
    if(hook)UnhookWinEvent(hook);
    if(notifyWindow==panel.hwnd)notifyWindow=nullptr;
    for(Pane* p:{&panel,&mini,&card,&toast,&tip}){p->dispatch={};p->hide();}
    bar.reset();sideBar.reset();tracker.reset();feed.reset();
}
void App::createWindows(){
    for(Pane* p:{&panel,&mini,&card,&toast,&tip}){
        p->create(test);
        p->dispatch=[this](Pane& pane,UINT m,WPARAM w,LPARAM l){return handle(pane,m,w,l);};
    }
    BOOL enabled=FALSE;
    anim=!test&&SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&enabled,0)&&enabled;
}
int App::run(HANDLE wake,bool background,bool withCodex){
    signal=wake;launched=withCodex;exitAfter=tickMs()+90000;
    offset.load(dir,state);
    try{guard.Load(dir+L"\\route-guard.txt");}catch(...){}
    createWindows();
    view->Guard=guard.Choice;
    feed=std::make_unique<Feed>(home,panel.hwnd,dataReady);
    tracker=std::make_unique<ModelTracker>(panel.hwnd,geometry);
    bar=std::make_unique<InlineControl>([this](HWND h,UINT m,POINT pt,int id){handoff({h,m,pt,id});});
    notifyWindow=panel.hwnd;
    hook=SetWinEventHook(EVENT_SYSTEM_FOREGROUND,EVENT_SYSTEM_FOREGROUND,nullptr,foreground,0,0,WINEVENT_OUTOFCONTEXT);
    SetTimer(panel.hwnd,Heart,125,nullptr);
    locate(GetForegroundWindow());
    if(!background)activate();
    tick();request();
    MSG msg{};int rc;
    while((rc=GetMessageW(&msg,nullptr,0,0))>0){TranslateMessage(&msg);DispatchMessageW(&msg);}
    return rc<0?1:int(msg.wParam);
}
void App::locate(HWND fg){
    auto previous=host;auto previousPid=hostPid;
    if(host&&(!IsWindow(host)||windowPid(host)!=hostPid))host=nullptr;
    if(fg!=prevFg){
        prevFg=fg;
        if(windowPid(fg)!=pid&&viable(fg)){host=fg;standalone=false;}
    }
    if(!host&&tickMs()>=nextSearch){
        nextSearch=tickMs()+2000;EnumWindows(findHost,reinterpret_cast<LPARAM>(&host));
    }
    hostPid=windowPid(host);
    if(previous!=host||previousPid!=hostPid){
        history.Reset();manual.clear(nowMs());pool.reset();route.reset();++revision;settings=draft=false;
        resetAnchor();nextPoll=0;dirty=true;
        view=std::make_shared<View>();view->Desktop=host!=nullptr;view->Guard=guard.Choice;++generation;
        toast.hide();visibleNotice.clear();
        if(open){panel.layout.reset();state.filter=state.agentPage=state.workspacePage=0;state.trend=state.previous=false;}
    }
}
void App::resetAnchor(){
    resetHover();dock.Reset();probe.Reset();filter.Clear();aligned=false;hadSelector=false;
    nextAlign=0;lastFrame={};birth=0;cached.clear();pending.clear();
    if(bar)bar->Clear();
    presentSide({});
    if(tracker)tracker->Follow(nullptr,0,1,false,false);
    if(host&&!test)restore();
}
void App::restore(){
    HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,hostPid);
    if(!process)return;
    FILETIME start{},exit{},kernel{},user{};auto ok=GetProcessTimes(process,&start,&exit,&kernel,&user);CloseHandle(process);
    if(!ok)return;
    birth=(int64_t(start.dwHighDateTime)<<32)+start.dwLowDateTime+504911232000000000LL;
    std::ifstream file(std::filesystem::path(dir+L"\\last-model-position.txt"));int64_t a[12]{};
    if(file.peek()==0xef)file.ignore(3);
    for(auto& n:a)if(!(file>>n))return;
    auto r=windowRect(host);double scale=scaleOf(host);
    if(a[0]!=hostPid||a[1]!=birth||a[2]!=reinterpret_cast<intptr_t>(host)||a[3]!=GetDpiForWindow(host)||
       a[4]!=width(r)||a[5]!=height(r)||a[6]<0||a[6]>=a[7]||a[7]>=a[8]||a[8]>=a[9]||
       a[9]>width(r)||a[10]<16*scale||a[10]>=height(r)||a[7]-a[6]<29*scale||
       std::abs(Dock::LastCenter(int(a[8]),scale,a[11]!=0)-a[7])>1)return;
    dock.Left=r.left+int(a[6]);dock.LastIcon=r.left+int(a[7]);dock.Picker=r.left+int(a[8]);
    dock.ComposerRight=r.left+int(a[9]);dock.Center=dock.ModelMid=r.top+int(a[10]);
    dock.Right=dock.LastIcon+px(14*scale);dock.NativeRing=a[11]!=0;dock.Scale=scale;aligned=hadSelector=true;
}
void App::remember(){
    if(!birth||test)return;
    auto r=windowRect(host);
    std::ostringstream b;
    b<<hostPid<<' '<<birth<<' '<<reinterpret_cast<intptr_t>(host)<<' '<<GetDpiForWindow(host)<<' '
     <<width(r)<<' '<<height(r)<<' '<<dock.Left-r.left<<' '<<dock.LastIcon-r.left<<' '
     <<dock.Picker-r.left<<' '<<dock.ComposerRight-r.left<<' '<<dock.ModelMid-r.top<<' '<<dock.NativeRing;
    if(pending!=b.str()){pending=b.str();saveAfter=tickMs()+650;return;}
    if(pending!=cached&&tickMs()>=saveAfter&&writePref(dir,L"last-model-position.txt",pending))cached=pending;
}
void App::position(){
    if(shutdown||test)return;
    const bool anchored=visibleHost(host)&&!standalone;
    auto area=workArea(anchored?host:panel.hwnd);
    RECT r=area;
    if(anchored){
        RECT outer{};
        if(FAILED(DwmGetWindowAttribute(host,DWMWA_EXTENDED_FRAME_BOUNDS,&outer,sizeof(outer))))outer=windowRect(host);
        if(!IntersectRect(&r,&outer,&area)||width(r)<150||height(r)<180)r=area;
    }
    dpi=scaleOf(anchored?host:panel.hwnd);
    bool active=anchored&&GetForegroundWindow()==host;
    if(!anchored||settings)tracker->Follow(nullptr,0,1,false,false);
    if(state.follow){
        mini.hide();
        std::optional<InlineSlot> placement;
        SideSlot side;
        RECT client{};
        if(anchored&&!settings){
            if(!EqualRect(&r,&lastFrame)||frameDpi!=dpi){
                if(aligned&&!hadSelector&&!IsRectEmpty(&lastFrame))dock.Reframe(lastFrame,r,dpi/frameDpi);
                if(shown==SideChip)cardStamp=-1;
                lastFrame=r;frameDpi=dpi;filter.Clear();nextAlign=0;
            }
            ComposerLayout layout;
            auto native=usage.Read();auto fix=tracker->Follow(host,hostPid,dpi,native.value_or(dock.NativeRing),active,&layout,&side,&client);
            if(fix){
                dock.CopyGeometry(*fix);aligned=true;filter.Clear();
                hadSelector=true;nextAlign=tickMs()+120;
                placement=layout.Place(dock,dpi);
                if(placement)remember();
            }else if(!hadSelector&&IsRectEmpty(&side.body)&&layout.CanProbe(dpi)){
                if(active&&!menuUp&&!mouseDown()&&tickMs()>=nextAlign){
                    probe.ShowUsage=native;
                    bool found=probe.Locate(r.left,r.top,width(r),height(r),dpi,aligned?&dock:nullptr);
                    bool blocked=probe.Obscured||(aligned&&CandidateOverlaps(dock,dpi,host,panel.hwnd,card.hwnd))||
                        (found&&(!aligned||probe.UnsafeAfterLayout(dock,dpi))&&CandidateOverlaps(probe,dpi,host,panel.hwnd,card.hwnd));
                    aligned=filter.Observe(dock,probe,found,aligned,blocked,dpi,tickMs());
                    nextAlign=tickMs()+(filter.Waiting()||blocked?90:240);
                }
                if(aligned)placement=layout.Place(dock,dpi);
            }
        }
        presentInline(placement,&client);
        presentSide(side,&client);
    }else{
        bar->Clear();presentSide({});pitch=28;
        if(anchored&&!settings)tracker->Follow(host,hostPid,dpi,false,active);
    }
    if(open||!state.follow)placePanel(r,area,anchored);
}
void App::presentInline(const std::optional<InlineSlot>& placement,const RECT* client){
    if(!placement){
        if(shown&&shown!=SideChip)resetHover();
        bar->Clear();
        return;
    }
    pitch=placement->pitch;
    const RECT target=placement->bounds;
    const int sw=width(target),sh=height(target);
    if(iconStamp!=generation||iconPitch!=pitch||iconScale!=dpi||iconChip!=shown||!iconEmbedded||icons.w!=sw||icons.h!=sh){
        Canvas c;strip(c,*view,sw/dpi,sh/dpi,pitch,shown,true,nowMs());
        render(icons,sw,sh,dpi,c);iconStamp=generation;iconPitch=pitch;iconScale=dpi;iconChip=shown;iconEmbedded=true;
    }
    bar->Present(host,hostPid,target,pitch*dpi,dpi,icons.pixels.data(),icons.pixels.size()*4,client);
}
void App::presentSide(SideSlot placement,const RECT* client){
    if(!IsRectEmpty(&placement.bounds)){
        const RECT viewport=sideViewport(placement,lastFrame,dpi);
        if(IsRectEmpty(&viewport))placement={};
    }
    if(IsRectEmpty(&placement.bounds)){
        if(shown==SideChip)resetHover();
        if(sideBar)sideBar->Clear();
        if(!IsRectEmpty(&sideSlot.bounds))++sideEpoch;
        sideSlot={};sideData.reset();sideDismissed=false;sideDirty=true;
        return;
    }
    if(IsRectEmpty(&sideSlot.bounds))nextPoll=0;
    if(shown==SideChip&&(!EqualRect(&sideSlot.body,&placement.body)||
                         !EqualRect(&sideSlot.bounds,&placement.bounds)))cardStamp=-1;
    sideSlot=placement;
    if(!sideBar)sideBar=std::make_unique<InlineControl>([this](HWND h,UINT m,POINT pt,int id){
        handoff({h,m,pt,id?SideChip:0});
    },test,true);
    const int size=width(placement.bounds);
    if(sideDirty||sideHighlighted!=(shown==SideChip)||ring.w!=size||ringScale!=dpi){
        Canvas c;sideHighlighted=shown==SideChip;
        sideRing(c,sideData?&*sideData:nullptr,size/dpi,sideHighlighted);
        render(ring,size,size,dpi,c);ringScale=dpi;sideDirty=false;
    }
    sideBar->Present(host,hostPid,placement.bounds,size,dpi,ring.pixels.data(),ring.pixels.size()*4,client);
}
void App::setSideData(std::optional<SideUsage> data){
    if(!data&&!sideData)return;
    if(data&&sideData&&data->Id==sideData->Id&&data->Requests==sideData->Requests&&
       data->Sum.Input==sideData->Sum.Input&&data->Sum.Output==sideData->Sum.Output&&
       data->Sum.Cached==sideData->Sum.Cached&&data->Last.Total()==sideData->Last.Total()&&
       data->Context==sideData->Context&&data->Window==sideData->Window)return;
    if(shown==SideChip){
        // Drop the old surface and its pending click synchronously. The
        // next pointer tick may otherwise expand a different conversation,
        // or remain suspended while the old button is held down.
        if(sideData&&(!data||sideData->Id!=data->Id))resetHover();
        cardStamp=-1;
    }
    sideData=std::move(data);sideDirty=true;
    if(!test)PostMessageW(panel.hwnd,geometry,0,0);
}
void App::placePanel(RECT r,RECT area,bool anchored){
    const int gap=px(10*dpi);
    int w=px((open?356:124)*dpi),h=px(33*dpi);
    if(open){
        int tallest=px((view->Quota&&view->Quota->Values.size()>1?812:790)*dpi);
        h=std::min(tallest,std::max(height(r)-2*gap,std::min(height(area)-2*gap,px(450*dpi))));
    }
    int x=r.right-gap-w,y=r.bottom-gap-h;
    if(anchored&&area.right-r.right>=w+2*gap)x=r.right+gap;
    if(!open){
        if(state.bottom){
            x=(r.left+r.right-w)/2;
            y=anchored&&area.bottom-r.bottom>=h+gap?r.bottom+gap/2:r.bottom-h-px(6*dpi);
        }else if(x<r.right)y=r.bottom-h-px(std::min(166*dpi,height(r)*.32));
        x+=px(offset.dx*dpi);y+=px(offset.dy*dpi);
    }
    auto b=bounds(fit(x,area.left+2,area.right-w-2),fit(y,area.top+2,area.bottom-h-2),w,h);
    if(open){
        mini.hide();
        for(auto ime:StatusBars())b=ClearStatusBar(b,ime,area,dpi,true);
        bool update=panelStamp!=generation||!panel.visible()||height(b)!=height(panel.region)||panel.scale!=dpi;
        if(update){
            auto& layout=panel.layout;layout.content={};
            layout.content.height=body(layout.content,*view,state,nowMs());
            layout.dashboard(*view,state,nowMs(),height(b)/dpi);
            panelStamp=generation;
        }
        panel.show(b,dpi,update);
    }else{
        bool update=iconStamp!=generation||iconChip!=shown||iconScale!=dpi||iconEmbedded||!mini.visible();
        if(update){
            mini.layout.reset();strip(mini.layout.frame,*view,w/dpi,h/dpi,pitch,shown,false,nowMs());
            iconStamp=generation;iconScale=dpi;iconChip=shown;iconEmbedded=false;
        }
        mini.show(b,dpi,update);
    }
}

bool App::mouseDown()const{return pressChip||dragging||dragScroll||panel.layout.pressed>=0||card.layout.pressed>=0;}
void App::recoverPress(bool released){
    // Non-activating popups can lose button-up outside their bounds. Cancel
    // only after two idle timer ticks with neither a held nor a queued click.
    if(!released||!mouseDown()){missedUp=false;return;}
    if(!missedUp){missedUp=true;return;}
    missedUp=false;
    for(auto p:{&panel,&card,&mini}){
        if(!test&&GetCapture()==p->hwnd)ReleaseCapture();
        if(p->layout.pressed>=0){p->layout.pressed=-1;if(p->visible())p->paint();}
    }
    pressChip=0;dragging=dragScroll=false;
}
void App::tick(){
    if(shutdown||test)return;
    for(auto p:{&panel,&mini,&tip,&toast})p->releaseIdle();
    if(!fadeStart)card.releaseIdle();
    if(signal&&WaitForSingleObject(signal,0)==WAIT_OBJECT_0){activate();return;}
    auto fg=GetForegroundWindow();
    DWORD owner=windowPid(fg);auto now=tickMs();
    if(!open&&visibleHost(host)&&fg!=host&&owner!=pid&&InputWindow(fg)){
        auto rect=windowRect(fg);
        if(Dock::PopupSize(width(rect),height(rect),dpi)){filter.Clear();return;}
    }
    locate(fg);
    if(toast.visible()&&(fg!=host||settings||open||now>=hideAt))toast.hide();
    if(launched){
        if(host)exitAfter=now+12000;
        else if(!open&&now>=exitAfter){shutdown=true;PostQuitMessage(0);return;}
    }
    const bool ours=owner==pid,inHost=host&&owner==hostPid&&visibleHost(host);
    if(inHost)standalone=false;
    if(!menuUp&&!mouseDown()){
        if(ours)wasActive=true;
        if(!ours&&!inHost){
            if(standalone&&wasActive){standalone=false;wasActive=false;}
            if(!standalone){
                resetHover();tip.hide();panel.hide();mini.hide();
                if(!open&&state.follow&&visibleHost(host))position();
                else{bar->Clear();presentSide({});tracker->Follow(nullptr,0,1,false,false);}
                return;
            }
        }
        if(inHost&&wasActive&&open&&!state.pinned)collapse();
        if(inHost)wasActive=false;
    }
    position();
    if(!open&&!inspectTimer&&!menuUp&&!mouseDown()){
        for(HWND h:{stripWindow(),sideBar?sideBar->Handle():nullptr}){
            auto r=windowRect(h);
            if(h&&IsWindowVisible(h)&&PtInRect(&r,cursor())){startInspect();inspect();break;}
        }
    }
    if(now>=nextPoll)request();
}
App::S App::routeKey() const {
    return std::to_wstring(reinterpret_cast<intptr_t>(host))+L"|"+route.value_or(L"");
}
ModelChoice App::readPicker(){
    if(!tracker||settings||standalone||view->Manual)return {};
    std::optional<PickerHistory::Reading> selected;
    auto sample=tracker->Selection(host,&selected);
    if(!sample)return {};
    if(draft||(route&&!route->empty())){
        const auto prior=manual.accepted;
        manual.observe(sample->Choice,selected);
        if(selected&&prior!=manual.accepted)history.Confirm(routeKey(),*selected);
        history.Add(*sample);
    }
    return sample->Choice;
}
void App::request(){
    if(!feed||shutdown||test)return;
    ModelChoice picker=readPicker();
    bool force=dirty||(!view->Manual&&!view->Picker.Same(picker))||
        view->ManualEffort!=manual.applies(picker,guard.Choice);
    const auto side=IsRectEmpty(&sideSlot.bounds)?0:sideEpoch;
    if(feed->request({host,hostPid,revision,force,reload,draft,route,view,picker,side})){
        dirty=reload=false;nextPoll=tickMs()+250;
    }
}
void App::accept(){
    if(!feed)return;
    auto u=feed->take();if(!u||shutdown)return;
    if(u->failed||u->revision!=revision||u->host!=host||u->pid!=hostPid){
        if(u->failed&&u->sideEpoch==sideEpoch)setSideData({});
        dirty=true;if(!u->failed)nextPoll=0;return;
    }
    if(settings!=u->settings){
        settings=u->settings;
        manual.clear(nowMs());view->ManualEffort=false;
        if(state.follow){
            resetHover();filter.Clear();nextAlign=0;
            if(settings){bar->Clear();presentSide({});tracker->Follow(nullptr,0,1,false,false);toast.hide();}
        }
    }
    if(u->sideEpoch==sideEpoch)setSideData(std::move(u->side));
    else if(u->route!=route)setSideData({});
    if(!u->view)return;
    bool nav=u->route!=route||u->pool!=pool||draft!=u->draft;
    if(!nav&&mouseDown()){dirty=true;return;}
    if(nav){
        const bool fromDraft=draft&&pool&&pool==u->pool&&u->route&&!u->route->empty();
        history.Navigate(fromDraft);
        if(!fromDraft)manual.clear(nowMs());
        resetHover();cancelTip();toast.hide();filter.Clear();nextAlign=0;
        if(GetCapture()==panel.hwnd)ReleaseCapture();
    }
    auto before=view->Current;
    view=std::move(u->view);route=u->route;pool=std::move(u->pool);draft=u->draft;
    auto curr=view->Current;
    if(nav||!before||!curr||before->Id!=curr->Id||before->Account!=curr->Account){
        state.filter=state.agentPage=state.workspacePage=0;state.trend=state.previous=false;
        panel.layout.scroll=card.layout.scroll=0;panel.layout.focus=-1;
    }
    if(pool&&curr&&!view->Manual)pool->Pin(route,L"");
    if(!nav&&!settings&&!view->Manual&&!test)view->Picker=readPicker();
    if(!settings&&!view->Manual&&curr&&route&&curr->Id==*route){
        view->Before=history.Before(routeKey(),curr->Route.Started,curr->Turns==1);
    }
    view->ManualEffort=!settings&&!view->Manual&&manual.applies(view->Picker,guard.Choice);
    view->Guard=guard.Choice;++generation;
    if(!menuUp){tick();notice();}
}
void App::notice(){
    auto& v=*view;
    bool issue=v.Alert()||v.FingerprintChanged();
    if(v.ManualEffort||!v.Guard.Known()||v.Picker.Same(v.Guard)||(v.Guard.Selection().empty()&&v.Guard.Model==v.Picker.Model))
        lastPreference.clear();
    if((!issue&&!v.PreferenceDiffers())||open||settings||standalone||v.Manual||!visibleHost(host)||GetForegroundWindow()!=host){
        toast.hide();return;
    }
    auto text=noticeText(v);
    if(visibleNotice!=text)toast.hide();
    S key=std::to_wstring(reinterpret_cast<intptr_t>(host))+L"|"+route.value_or(L"")+L"|";
    if(issue){
        if(!v.Current||!route||v.Current->Id!=*route)return;
        const AgentRoute* agent=nullptr;
        auto check=v.PrimaryIssue(agent);if(!check)return;
        auto delta=nowMs()-check->NoticeTime(agent?agent->At:v.Current->At);
        if(delta>90000||delta< -5000)return;
        const auto& t=check->Turn;
        key+=(agent?agent->Id:S(L"main"))+L"|"+t.Id+L"|"+std::to_wstring(t.Started)+L"|"+std::to_wstring(check->Priority());
        if(t.Redirected)key+=L"|"+t.From.Model+L"|"+t.To.Model;
        if(announced.count(key))return;
        if(announced.size()>=256)announced.clear();
        announced.insert(key);
    }else{
        key+=v.Guard.Model+L"|"+v.Guard.Selection()+L"|"+v.Picker.Model+L"|"+v.Picker.Selection();
        if(key==lastPreference)return;
        lastPreference=key;
    }
    visibleNotice=text;
    auto& layout=toast.layout;layout.reset();
    double high=ui::notice(layout.frame,v);
    auto area=workArea(host),r=windowRect(host);
    int w=px(328*dpi),h=int(std::ceil(high*dpi));
    auto b=bounds(std::max(int(area.left),std::min(int(r.right),int(area.right))-w-px(18*dpi)),
        fit(r.top+px(58*dpi),area.top,area.bottom-h),w,h);
    for(auto ime:StatusBars())b=ClearStatusBar(b,ime,area,dpi,false);
    toast.show(b,dpi);hideAt=tickMs()+7000;
}
void App::handoff(const Mouse& e){
    if(e.kind==WM_MOUSEMOVE&&movePending.exchange(true))return;
    std::lock_guard hold(mouseLock);
    events.push_back(e);
    if(events.size()==1)PostMessageW(panel.hwnd,mouseEvent,0,0);
}
void App::mouse(){
    std::deque<Mouse> work;
    {std::lock_guard hold(mouseLock);work.swap(events);}
    for(auto e:work){
        if(e.kind==WM_MOUSEMOVE)movePending=false;
        const bool side=sideBar&&sideBar->Handle()==e.from;
        if(shutdown||menuUp||!state.follow||settings||(!side&&stripWindow()!=e.from)||!IsWindowVisible(e.from))continue;
        if(e.kind==WM_LBUTTONUP){
            if(!visibleHost(host)||GetAncestor(e.from,GA_ROOT)!=host)continue;
            if(open&&!state.pinned)collapse();
            startInspect();inspect(e.id,e.pt);
        }else if(e.kind==WM_RBUTTONUP){if(side)resetHover();else menu();}
        else if(!open&&!inspectTimer){startInspect();inspect();}
    }
}
void App::startInspect(){
    if(!inspectTimer&&!test){SetTimer(panel.hwnd,Pointer,16,nullptr);inspectTimer=true;}
}
void App::hideCard(){
    if(!shown)return;
    if(tipOwner==&card)cancelTip();
    if(GetCapture()==card.hwnd)ReleaseCapture();
    card.hide();shown=0;cardStamp=-1;flashing=false;slot={};fadeStart=0;sideClicked=false;
    if(!test&&!shutdown)PostMessageW(panel.hwnd,geometry,0,0);
}
void App::resetHover(){
    hover.Reset();hideCard();
    if(inspectTimer){KillTimer(panel.hwnd,Pointer);inspectTimer=false;}
}
void App::inspect(int clicked,POINT pt){
    HWND ctrl=stripWindow();
    HWND side=sideBar?sideBar->Handle():nullptr;
    const bool mainVisible=ctrl&&IsWindowVisible(ctrl),sideVisible=side&&IsWindowVisible(side);
    if((open&&!(state.follow&&state.pinned&&(shown||clicked)))||(!mainVisible&&!sideVisible)||
       menuUp||dragging||shutdown){resetHover();return;}
    if(card.layout.pressed>=0)return;
    DWORD fg=windowPid(GetForegroundWindow());
    if(!clicked&&fg!=pid&&(fg!=hostPid||!hostPid)&&!standalone){resetHover();return;}
    if(!clicked)pt=cursor();
    const RECT r=mainVisible?windowRect(ctrl):RECT{},single=sideVisible?windowRect(side):RECT{};
    RECT area{};
    if(sideVisible)area=lastFrame;
    const bool downOutside=shown==SideChip&&!clicked&&!PtInRect(&single,pt)&&
        !PtInRect(&card.region,pt)&&(GetAsyncKeyState(GetSystemMetrics(SM_SWAPBUTTON)?VK_RBUTTON:VK_LBUTTON)&0x8000);
    inspectAt(clicked,pt,r,single,area,downOutside);
}
void App::inspectAt(int clicked,POINT pt,RECT r,RECT single,RECT area,bool downOutside){
    const bool sideVisible=!IsRectEmpty(&single);
    const bool onSide=PtInRect(&single,pt)!=FALSE;
    if(!onSide||clicked)sideDismissed=false;
    if((clicked==SideChip&&shown==SideChip&&sideClicked)||
       (shown==SideChip&&(downOutside||(!test&&(GetAsyncKeyState(VK_ESCAPE)&0x8000))))){
        sideDismissed=onSide;hover.Reset();hideCard();return;
    }
    if(sideDismissed)return;
    const double step=pitch*dpi;
    const bool sideTarget=clicked==SideChip||(!clicked&&(onSide||(shown==SideChip&&!PtInRect(&r,pt))));
    if(sideTarget&&!sideVisible){resetHover();return;}
    const bool crossing=shown==SideChip&&HoverState::Within(pt,slot,card.region);
    int id=sideTarget?hover.Update(tickMs(),onSide||clicked?SideChip:0,crossing,clicked!=0):
                      hover.Track(tickMs(),pt,r,step,slot,card.region,clicked);
    if(!id){
        hideCard();
        if(!hover.Tracking()&&inspectTimer){KillTimer(panel.hwnd,Pointer);inspectTimer=false;}
        return;
    }
    if(id==SideChip){
        if(!sideVisible){resetHover();return;}
        if(clicked==SideChip){sideClicked=true;cardStamp=-1;card.layout.scroll=0;}
        if(shown!=id||cardStamp<0||card.scale!=dpi||!EqualRect(&slot,&single)){
            showSideCard(single,area);
        }
        return;
    }
    RECT icon=bounds(px((r.left+r.right)*.5+(id-3)*step),r.top,px(step),height(r));
    if(clicked||shown!=id||cardStamp!=generation||card.scale!=dpi||!EqualRect(&slot,&icon))
        showCard(id,icon,clicked!=0);
    if(fadeStart){
        double t=std::clamp((tickMs()-fadeStart)/160.,0.,1.);
        double hidden=std::pow(1.-t,3.);
        RECT pos=card.region;OffsetRect(&pos,0,px((pos.top<slot.top?4.:-4.)*hidden*dpi));
        card.buffer.upload(card.hwnd,pos,BYTE(px(255*(1.-.9*hidden))));
        if(t>=1)fadeStart=0;
    }
    if(flashing&&tickMs()>=flashUntil){flashing=false;refreshPane(card);}
}
void App::showCard(int id,RECT icon,bool clicked){
    auto& ui=card.layout;
    bool entering=!shown,changed=shown!=id;
    if(changed){ui.reset();flashing=false;sideClicked=false;cancelTip();}
    if(changed||cardStamp!=generation||dpi!=card.scale){
        ui.content={};ui.content.height=flyout(ui.content,*view,id,nowMs());cardStamp=generation;
    }else if(clicked&&anim){
        flashing=true;flashUntil=tickMs()+240;
    }
    auto area=workArea(stripWindow());
    auto b=HoverState::Place(icon,area,int(std::ceil(328*dpi)),int(std::ceil((ui.content.height+1)*dpi)),dpi);
    slot=icon;shown=id;
    ui.card(height(b)/dpi,flashing);
    if(entering&&anim)fadeStart=tickMs();
    card.show(b,dpi,true,fadeStart?26:255);
    if(changed&&!test)PostMessageW(panel.hwnd,geometry,0,0);
}

void App::showSideCard(RECT icon,RECT area){
    // Use the visible composer width in physical pixels, including while
    // the splitter is moving. The input field stays outside the popup.
    auto box=sideViewport(sideSlot,area,dpi,sideClicked);
    if(IsRectEmpty(&box)){resetHover();return;}
    const bool below=box.top>=sideSlot.body.bottom;
    const int w=width(box);
    const bool changed=shown!=SideChip;
    auto& ui=card.layout;
    if(changed){ui.reset();flashing=false;fadeStart=0;cancelTip();}
    // Side data has its own invalidation path. Updates to the main chart
    // alone must not rebuild the surface, lose focus or move the close hit.
    if(changed||cardStamp<0||card.scale!=dpi||width(card.region)!=w||
       below!=(card.region.top>=sideSlot.body.bottom)){
        ui.content={};
        sideCard(ui.content,sideData?&*sideData:nullptr,w/dpi,sideClicked,below);
        cardStamp=generation;
    }
    const int h=std::min(height(box),int(std::ceil(ui.content.height*dpi)));
    if(below)box.bottom=box.top+h;
    else box.top=box.bottom-h;
    slot=icon;shown=SideChip;
    ui.card(h/dpi);
    card.show(box,dpi);
    if(changed&&!test)PostMessageW(panel.hwnd,geometry,0,0);
}

void App::changePage(int page){
    cancelTip();
    if(page==4&&state.page!=4&&!test){
        try{state.login=LoginStartup::Enabled();}catch(...){state.login=false;}
        try{state.withCodex=CodexStartup::Enabled();}catch(...){state.withCodex.reset();}
    }
    if(page!=7)state.agentPage=state.filter=0;
    if(page!=6)state.trend=state.previous=false;
    if(page!=2){state.workspaces=false;state.workspacePage=0;state.period=UsageMonth;}
    state.page=page;panel.layout.reset();++generation;
    if(!test)position();
}
void App::activate(int page){
    if(!open)standalone=!visibleHost(host)||(windowPid(GetForegroundWindow())!=hostPid&&windowPid(GetForegroundWindow())!=pid);
    resetHover();toast.hide();mini.hide();open=true;wasActive=false;
    dirty=true;nextPoll=0;
    changePage(page);
    if(!test&&panel.visible()){SetForegroundWindow(panel.hwnd);SetFocus(panel.hwnd);}
}
void App::collapse(){
    resetHover();cancelTip();open=false;wasActive=false;dragging=dragScroll=false;pressChip=0;
    if(GetCapture()==panel.hwnd||GetCapture()==mini.hwnd)ReleaseCapture();
    panel.hide();panel.layout.reset();panelStamp=-1;
    state.page=state.filter=state.agentPage=0;state.trend=state.previous=false;
    state.workspaces=false;state.workspacePage=0;state.period=UsageMonth;
    if(state.follow&&standalone)standalone=false;
    if(!test)position();
}
void App::setMode(int mode){
    state.follow=mode==0;state.bottom=mode==2;offset={};
    if(!test)offset.save(dir,state);
    filter.Clear();nextAlign=0;iconStamp=-1;++generation;
    if(!test)position();
}
void App::execute(Hit hit){
    cancelTip();
    try{
        switch(hit.action){
        case CloseSide:resetHover();return;
        case ExpandSide:
            if(shown==SideChip){
                sideClicked=true;cardStamp=-1;card.layout.reset();
                showSideCard(slot,lastFrame);
            }
            return;
        case Go: if(open&&!shown)changePage(hit.arg);else activate(hit.arg);return;
        case Collapse:collapse();return;
        case Pin:state.pinned=!state.pinned;if(!test)offset.save(dir,state);break;
        case SelectInline:setMode(0);break;
        case SelectSide:setMode(1);break;
        case SelectBottom:setMode(2);break;
        case Refresh:dirty=reload=true;nextPoll=0;request();break;
        case SelectSession:
            manual.clear(nowMs());view->ManualEffort=false;
            if(pool)pool->Pin(route,hit.value);
            ++revision;dirty=true;nextPoll=0;request();changePage(0);return;
        case ToggleLogin:
            if(!test){LoginStartup::Configure(!state.login);state.login=LoginStartup::Enabled();}
            break;
        case ToggleCodex:
            if(!test){CodexStartup::Configure(!CodexStartup::Enabled());state.withCodex=CodexStartup::Enabled();}
            break;
        case ExitApp:if(!test){shutdown=true;PostQuitMessage(0);}return;
        case SetGuard:case ClearGuard:{
            ModelChoice next;
            if(hit.action==SetGuard)next=!view->Picker.Model.empty()?view->Picker:view->Current?view->Current->Route.Config():ModelChoice{};
            if(!test)guard.Save(dir+L"\\route-guard.txt",next,nowMs());else guard.Choice=next;
            manual.clear(nowMs());view->ManualEffort=false;
            view->Guard=guard.Choice;lastPreference.clear();dirty=true;nextPoll=0;
            break;
        }
        case FilterAgent:state.filter=hit.arg;state.agentPage=0;panel.layout.focus=-1;break;
        case AgentPage:state.agentPage=std::max(0,hit.arg);break;
        case ToggleTrend:state.trend=!state.trend;state.previous=false;break;
        case SwitchWeek:state.previous=hit.arg==1;break;
        case UsageTab:case SwitchPeriod:
            if(hit.action==UsageTab)state.workspaces=hit.arg==1;
            else if(hit.arg>=0&&hit.arg<UsagePeriods)state.period=static_cast<UsagePeriod>(hit.arg);
            state.workspacePage=0;panel.layout.scroll=0;panel.layout.focus=-1;break;
        case WorkspacePage:state.workspacePage=std::max(0,hit.arg);panel.layout.focus=-1;break;
        case ShowMenu:menu();return;
        default:return;
        }
    }catch(const std::exception& e){
        if(hit.action==ToggleCodex)state.withCodex.reset();
        if(!test)MessageBoxW(panel.hwnd,(L"无法更新设置。\n"+fromUtf8(e.what())).c_str(),L"Codex Pulse",MB_ICONINFORMATION|MB_OK);
    }
    ++generation;position();
}
void App::menu(){
    if(menuUp||test)return;
    HMENU list=CreatePopupMenu();if(!list)return;
    menuUp=true;resetHover();cancelTip();
    const wchar_t* entries[]={L"展开 Codex Pulse",L"模型路由与子代理",L"收起为状态条",L"跟随当前对话",nullptr,
        L"紧靠模型栏左侧",L"停靠窗口右侧",L"停靠窗口底部",L"重新定位",nullptr,L"退出"};
    for(int i=0;i<int(std::size(entries));i++)AppendMenuW(list,entries[i]?MF_STRING:MF_SEPARATOR,i+1,entries[i]);
    auto pt=cursor();auto owner=open?panel.hwnd:mini.visible()?mini.hwnd:panel.hwnd;
    SetForegroundWindow(owner);
    int id=TrackPopupMenuEx(list,TPM_RETURNCMD|TPM_NONOTIFY|TPM_RIGHTBUTTON,pt.x,pt.y,owner,nullptr);
    DestroyMenu(list);menuUp=false;
    switch(id){
    case 1:activate();break;
    case 2:activate(7);break;
    case 3:collapse();break;
    case 4:if(pool)pool->Pin(route,L"");++revision;dirty=true;nextPoll=0;request();break;
    case 6:case 7:case 8:setMode(id-6);collapse();break;
    case 9:setMode(state.follow?0:state.bottom?2:1);break;
    case 11:shutdown=true;PostQuitMessage(0);break;
    }
}
void App::layoutPane(Pane& p){
    if(p.role==Role::Panel)p.layout.dashboard(*view,state,nowMs(),height(p.region)/p.scale);
    else if(p.role==Role::Card)p.layout.card(height(p.region)/p.scale,flashing);
}
void App::refreshPane(Pane& p){
    if(IsRectEmpty(&p.region))return;
    layoutPane(p);p.paint();
}
void App::cancelTip(){
    tipOwner=nullptr;
    if(panel.hwnd)KillTimer(panel.hwnd,ToolDelay);
    tip.hide();
}
void App::tooltip(){
    KillTimer(panel.hwnd,ToolDelay);
    if(!tipOwner||!tipOwner->visible()||menuUp||mouseDown())return;
    const auto& page=tipOwner->layout;
    if(page.hovered<0||page.hovered>=int(page.frame.hits.size()))return;
    const auto& help=page.frame.hits[page.hovered].tip;if(help.empty())return;
    auto pt=cursor();if(!PtInRect(&tipOwner->region,pt))return;
    auto& c=tip.layout.frame;c={};
    c.width=std::clamp(measure(help,12)+20.,68.,320.);
    size_t i=c.tile(0,0,c.width,0x303136,7);
    c.height=c.note(10,6,c.width-20,help,12,Text)+12;c.end(i,c.height);
    auto area=workArea(tipOwner->hwnd);
    int w=px(c.width*dpi),h=px(c.height*dpi);
    int y=pt.y+px(17*dpi);if(y+h>area.bottom)y=pt.y-h-px(6*dpi);
    tip.show(bounds(fit(pt.x,area.left,area.right-w),fit(y,area.top,area.bottom-h),w,h),dpi);
    SetTimer(panel.hwnd,ToolDelay,20000,nullptr);
}
void App::drag(POINT pt){
    int x=pt.x-down.x,y=pt.y-down.y;
    if(!dragging&&std::abs(x)+std::abs(y)<4*dpi)return;
    dragging=true;resetHover();offset.dx=oldx+px(x/dpi);offset.dy=oldy+px(y/dpi);position();
}
void App::key(Pane& p,WPARAM key){
    if(p.role!=Role::Panel||!open)return;
    auto& lay=p.layout;
    switch(key){
    case VK_ESCAPE:if(state.page)changePage(0);else collapse();return;
    case VK_TAB: if(lay.cycle(GetKeyState(VK_SHIFT)<0?-1:1))refreshPane(p);break;
    case VK_RETURN:case VK_SPACE:
        if(lay.focus>=0&&lay.focus<int(lay.frame.hits.size()))execute(lay.frame.hits[lay.focus]);
        break;
    case VK_PRIOR:case VK_NEXT:case VK_HOME:case VK_END:case VK_UP:case VK_DOWN:{
        double end=key==VK_HOME?0:key==VK_END?lay.limit:lay.scroll+(key==VK_PRIOR?-lay.port.h:key==VK_NEXT?lay.port.h:key==VK_UP?-36:36);
        if(lay.scrollTo(end)){cancelTip();lay.focus=-1;refreshPane(p);}
        break;
    }}
}
LRESULT App::handle(Pane& p,UINT msg,WPARAM w,LPARAM l){
    if(shutdown)return DefWindowProcW(p.hwnd,msg,w,l);
    if(&p==&panel){
        if(msg==geometry){
            HWND fg=GetForegroundWindow();
            if(!test&&!menuUp&&visibleHost(host)&&(state.follow||open)&&
               (!open||standalone||fg==host||windowPid(fg)==pid))position();
            return 0;
        }
        if(msg==dataReady){accept();return 0;}
        if(msg==mouseEvent){mouse();return 0;}
        if(msg==changedFocus){if(tracker)tracker->Wake();tick();return 0;}
        if(msg==WM_TIMER){
            if(w==Heart){
                MSG pendingUp{};
                if(mouseDown())recoverPress(
                    !(GetAsyncKeyState(GetSystemMetrics(SM_SWAPBUTTON)?VK_RBUTTON:VK_LBUTTON)&0x8000)&&
                    !PeekMessageW(&pendingUp,nullptr,WM_LBUTTONUP,WM_LBUTTONUP,PM_NOREMOVE));
                tick();
            }
            if(w==Pointer)inspect();
            if(w==ToolDelay){if(tip.visible())cancelTip();else tooltip();}
            return 0;
        }
    }
    auto& layout=p.layout;
    const double x=GET_X_LPARAM(l)/p.scale,y=GET_Y_LPARAM(l)/p.scale;
    switch(msg){
    case WM_PAINT:{PAINTSTRUCT ps{};BeginPaint(p.hwnd,&ps);EndPaint(p.hwnd,&ps);return 0;}
    case WM_DPICHANGED:case WM_DISPLAYCHANGE:
        if(panel.hwnd&&!test)PostMessageW(panel.hwnd,geometry,0,0);
        return 0;
    case WM_CLOSE:collapse();return 0;
    case WM_QUERYENDSESSION:return TRUE;
    case WM_ENDSESSION:if(w){shutdown=true;PostQuitMessage(0);}return 0;
    case WM_RBUTTONUP:if(&p==&mini)menu();return 0;
    case WM_KEYDOWN:key(p,w);return 0;
    case WM_SETCURSOR:
        if(LOWORD(l)==HTCLIENT){
            bool hand=&p==&mini||(layout.hovered>=0&&layout.hovered<int(layout.frame.hits.size())&&layout.frame.hits[layout.hovered].action!=Noop);
            SetCursor(LoadCursorW(nullptr,hand?IDC_HAND:IDC_ARROW));return TRUE;
        }
        break;
    case WM_MOUSEMOVE:{
        if(&p==&mini){
            if(pressChip&&(w&MK_LBUTTON))drag(cursor());
            else if(!inspectTimer&&!open){startInspect();inspect();}
            return 0;
        }
        if(dragScroll && &p==&panel){
            double range=layout.port.h-layout.thumb.h;
            if(range>0&&layout.scrollTo(priorScroll+(cursor().y-down.y)/p.scale*layout.limit/range))refreshPane(p);
            return 0;
        }
        TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,p.hwnd,0};TrackMouseEvent(&track);
        int index=layout.at(x,y);
        if(index!=layout.hovered){
            cancelTip();layout.hovered=index;p.paint();
            if(!test&&index>=0&&!layout.frame.hits[index].tip.empty()){
                tipOwner=&p;SetTimer(panel.hwnd,ToolDelay,320,nullptr);
            }
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        if(tipOwner==&p)cancelTip();
        if(layout.hovered>=0){layout.hovered=-1;if(p.visible())p.paint();}
        return 0;
    case WM_MOUSEWHEEL:{
        if(&p==&mini||mouseDown())return 0;
        wheel+=GET_WHEEL_DELTA_WPARAM(w);const int clicks=wheel/WHEEL_DELTA;
        wheel%=WHEEL_DELTA;
        if(clicks&&layout.scrollTo(layout.scroll-48*clicks)){layout.focus=-1;cancelTip();refreshPane(p);}
        return 0;
    }
    case WM_LBUTTONDOWN:{
        missedUp=false;cancelTip();down=cursor();
        if(&p==&mini){
            pressChip=HoverState::ChipAt(down,mini.region,pitch*dpi);oldx=offset.dx;oldy=offset.dy;dragging=false;
            if(!test&&pressChip)SetCapture(p.hwnd);
            return 0;
        }
        if(&p==&panel&&layout.thumb.h>0&&x>=layout.thumb.x-2&&layout.port.y<=y&&y<layout.port.y+layout.port.h){
            if(y<layout.thumb.y||y>=layout.thumb.y+layout.thumb.h){
                layout.scrollTo(layout.scroll+(y<layout.thumb.y?-layout.port.h:layout.port.h));refreshPane(p);
            }else{dragScroll=true;priorScroll=layout.scroll;if(!test)SetCapture(p.hwnd);}
            return 0;
        }
        layout.pressed=layout.at(x,y,true);layout.focus=-1;
        if(layout.pressed>=0){if(!test)SetCapture(p.hwnd);p.paint();}
        return 0;
    }
    case WM_LBUTTONUP:{
        const int pressed=layout.pressed,chip=pressChip;bool moved=dragging;
        layout.pressed=-1;pressChip=0;dragging=dragScroll=false;
        if(!test&&GetCapture()==p.hwnd)ReleaseCapture();
        if(&p==&mini){
            if(moved){if(!test)offset.save(dir,state);}
            else{
                POINT at=cursor();int dest=HoverState::ChipAt(at,mini.region,pitch*dpi);
                if(HoverState::Clicked(chip,dest,down,at,dpi)){startInspect();inspect(chip,at);}
            }
        }else if(pressed>=0&&pressed<int(layout.frame.hits.size())){
            p.paint();if(pressed==layout.at(x,y,true))execute(layout.frame.hits[pressed]);
        }
        return 0;
    }
    case WM_CANCELMODE:case WM_CAPTURECHANGED:
        dragging=dragScroll=false;pressChip=0;
        if(layout.pressed>=0){layout.pressed=-1;if(p.visible())p.paint();}
        break;
    }
    return DefWindowProcW(p.hwnd,msg,w,l);
}
}
