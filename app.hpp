#pragma once
#include "window.hpp"
#include "feed.hpp"
#include "dock.hpp"
#include "tracker.hpp"
#include "strip.hpp"
#include "hover.hpp"
#include "effort.hpp"
#include <set>
#include <atomic>

namespace pulse {
class App {
public:
    explicit App(bool isolated=false);
    ~App();
    int run(HANDLE signal,bool background,bool withCodex);
private:
    friend struct AppTest;
    using S=std::wstring;
    static constexpr UINT geometry=WM_APP+10,dataReady=WM_APP+11,mouseEvent=WM_APP+12,changedFocus=WM_APP+13;
    static constexpr UINT_PTR Heart=1,Pointer=2,ToolDelay=3;
    const bool test;
    const S home,dir;
    DWORD pid=GetCurrentProcessId(),hostPid=0;
    HWND host=nullptr,prevFg=nullptr;
    HWINEVENTHOOK hook=nullptr;
    HANDLE signal=nullptr;
    Pane panel{Role::Panel},mini{Role::Mini},card{Role::Card},toast{Role::Notice},tip{Role::Tip};
    Pane* tipOwner=nullptr;
    bool launched=false,standalone=false,open=false,menuUp=false,wasActive=false,shutdown=false;
    bool settings=false,draft=false,dirty=true,reload=false,aligned=false,hadSelector=false,anim=false;
    int64_t nextPoll=0,nextSearch=0,nextAlign=0,exitAfter=0,hideAt=0,saveAfter=0;
    double dpi=1,frameDpi=1;
    uint64_t revision=0;
    std::optional<S> route;
    std::shared_ptr<ConversationPool> pool;
    std::shared_ptr<View> view=std::make_shared<View>();
    ui::State state;
    ui::Anchor offset;
    ContextOption usage;
    Dock dock,probe;
    DockFilter filter;
    RECT lastFrame{},slot{};
    int64_t birth=0;
    std::string cached,pending;
    PickerHistory history;
    EffortOverride manual;
    RouteGuard guard;
    std::unique_ptr<Feed> feed;
    std::unique_ptr<ModelTracker> tracker;
    std::unique_ptr<InlineControl> bar;
    ui::Image icons;
    static constexpr int SideChip=5;
    std::unique_ptr<InlineControl> sideBar;
    SideSlot sideSlot;
    std::optional<SideUsage> sideData;
    ui::Image ring;
    uint64_t sideEpoch=1;
    bool sideHighlighted=false,sideDismissed=false,sideClicked=false,sideDirty=true;
    int pitch=26,shown=0;
    int64_t fadeStart=0,flashUntil=0;
    bool inspectTimer=false,flashing=false;
    HoverState hover;
    struct Mouse { HWND from;UINT kind;POINT pt;int id; };
    std::mutex mouseLock;
    std::deque<Mouse> events;
    std::atomic_bool movePending{};
    std::set<S> announced;
    S lastPreference,visibleNotice;
    POINT down{};
    int pressChip=0,oldx=0,oldy=0;
    bool dragging=false,dragScroll=false,missedUp=false;
    double priorScroll=0;
    int wheel=0;
    int64_t generation=1,iconStamp=-1,cardStamp=-1,panelStamp=-1;
    int iconPitch=0,iconChip=-1;
    double iconScale=0,ringScale=0;
    bool iconEmbedded=false;
    void createWindows();
    void locate(HWND fg);
    void resetAnchor();
    void restore();
    void remember();
    void position();
    void presentInline(const std::optional<InlineSlot>& placement,const RECT* client=nullptr);
    void presentSide(SideSlot placement,const RECT* client=nullptr);
    void setSideData(std::optional<SideUsage> data);
    void showSideCard(RECT icon,RECT area);
    void placePanel(RECT frame,RECT area,bool anchored);
    void tick();
    void recoverPress(bool released);
    S routeKey() const;
    ModelChoice readPicker();
    void request();
    void accept();
    void notice();
    void handoff(const Mouse& event);
    void mouse();
    void menu();
    void activate(int page=0);
    void changePage(int page);
    void collapse();
    void execute(ui::Hit hit);
    void startInspect();
    void resetHover();
    void hideCard();
    void inspect(int clicked=0,POINT pt={});
    void inspectAt(int clicked,POINT pt,RECT main,RECT single,RECT area,bool downOutside=false);
    void showCard(int id,RECT icon,bool clicked);
    void refreshPane(Pane& p);
    void layoutPane(Pane& p);
    void cancelTip();
    void tooltip();
    void drag(POINT pt);
    void setMode(int mode);
    void key(Pane& p,WPARAM key);
    HWND stripWindow()const{return state.follow?(bar?bar->Handle():nullptr):mini.hwnd;}
    bool mouseDown()const;
    LRESULT handle(Pane& p,UINT msg,WPARAM w,LPARAM l);
};
}
