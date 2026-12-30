#pragma once
#include "metrics.hpp"
#include <windows.h>
#include <string>
#include <vector>
#include <cstdint>
#include <algorithm>
#include <cmath>
#include <memory>

namespace pulse::ui {
using S = std::wstring;
using Color = unsigned;  // RGB, or None for fully transparent
constexpr Color Text=0xF3F3F5,Sub=0xC0C1C6,Dim=0x9B9CA4,Blue=0x80B1FF,Green=0x8CCBA9,
 Amber=0xE9B572,Edge=0x343438,Track=0x393A40,Card=0x1C1D20,Base=0x161719,
 Muted=0x27282D,Ink=0x5598FF,Red=0xFF9898,RedBg=0x3C2429,None=0xFFFFFFFFu;
enum Align { Left,Center,Right };
enum Action { Noop,Go,Pin,Collapse,Refresh,SelectSession,SelectInline,SelectSide,SelectBottom,
              ToggleLogin,ToggleCodex,ExitApp,SetGuard,ClearGuard,FilterAgent,AgentPage,ToggleTrend,SwitchWeek,
              UsageTab,SwitchPeriod,WorkspacePage,ShowMenu,CloseSide,ExpandSide };
struct State {
    int page=0,filter=0,agentPage=0;
    bool pinned=false,follow=true,bottom=false,login=false,trend=false,previous=false;
    bool workspaces=false;
    UsagePeriod period=UsageMonth;
    int workspacePage=0;
    std::optional<bool> withCodex;
};
struct Box { double x{},y{},w{},h{};
    bool contains(double px,double py) const {return px>=x&&py>=y&&px<x+w&&py<y+h;}
};
struct Hit {Box box;Action action=Noop;int arg=0;S tip,value;Color hover=0x303136;};
struct Point { double x{},y{}; };
struct Op {
    enum Kind{Rect,Line,Ellipse,Arc,Label,Icon,Hot,Series} kind{};
    Box b,clip; Color fg=None,bg=None;
    double size{},radius{},pen{},start{},sweep{};
    S str;Align align=Left;bool bold=false;
    int hit=-1;
    std::vector<Point> points;
    bool bezier=false,flatEnds=false;
};
struct Canvas {
    std::vector<Op> ops;
    std::vector<Hit> hits;
    double width=328,height=0;
    void rect(double x,double y,double w,double h,Color fill,double radius=0,Color edge=None,double pen=1);
    void line(double x,double y,double x2,double y2,Color color=Edge,double pen=1);
    void ellipse(double x,double y,double w,double h,Color fill,Color edge=None,double pen=1);
    void arc(double x,double y,double w,double h,double startDeg,double sweepDeg,Color color,double pen);
    void text(double x,double y,double w,double h,const S& label,double size=13,Color color=Text,bool bold=false,Align a=Left);
    void icon(double x,double y,double size,const S& name,Color color=Sub);
    void bar(double x,double y,double w,double h,double percent,Color color=Blue,Color track=Track);
    double note(double x,double y,double w,const S& label,double size=12,Color color=Dim); // draws wrapped; returns height
    void hit(double x,double y,double w,double h,Action action,int arg=0,const S& tip=L"",const S& value=L"",Color hover=0x303136); // call after bg before text
    void button(double x,double y,double w,double h,const S& title,Action action,int arg=0,const S& tip=L"",Color bg=0x233045,Color fg=Blue,const S& value=L"");
    size_t tile(double x,double y,double w,Color fill=Card,double radius=12); // sets height later
    void end(size_t index,double bottom);
};
// Body coordinates: logical pixels, origin top left. Return total height, including any margins.
// Dashboard content 328 wide; caller clips to viewport and supplies header/footer separately.
double body(Canvas& c,const View& v,const State& s,int64_t nowMs); // all main pages, delegates to routes() for page 7
double routes(Canvas& c,const View& v,const State& s,int64_t nowMs);
double routeLink(Canvas& c,const View& v,double x,double y,double w,bool hover); // returns HEIGHT
double notice(Canvas& c,const View& v); // width 328; includes background
S noticeText(const View& v);
double flyout(Canvas& c,const View& v,int id,int64_t nowMs); // width 328; includes background
void strip(Canvas& c,const View& v,double width,double height,int pitch,int highlight,bool embedded,int64_t nowMs);
void sideRing(Canvas& c,const SideUsage* usage,double size,bool highlight);
constexpr int SidePeekWidth=180,SideDetailWidth=224;
double sideCard(Canvas& c,const SideUsage* usage,double width,bool details,bool below=false);
void weekBar(Canvas& c,double x,double y,double w,double h,double percent,const Week* week);
S outcome(const Week& w);
void spark(Canvas& c,double x,double y,double w,double h,const Log& l);
double measure(const S& s,double size,bool bold=false);
// Share a memory DC and fonts while laying out a batch of labels. The
// owner is always scoped to the layout, never to a thread or application.
class TextMetrics {
    struct Impl;
    std::unique_ptr<Impl> impl;
public:
    TextMetrics();
    ~TextMetrics();
    double width(const S& s,double size,bool bold=false) const;
};
S format(double n); S pct(double n); S rate(double n); S timeMs(double n); S num(int64_t n);
S local(int64_t ms,const S& fmt); S leftTime(int64_t seconds); S model(S m);
const WindowLimit* mainLimit(const View& v);
bool fresh(const WindowLimit& l,int64_t nowMs);
S planName(S plan);
struct Image { int w=0,h=0;std::vector<uint32_t> pixels;uint32_t* external=nullptr; };
void render(Image& image,int w,int h,double scale,const Canvas& canvas,int hovered=-1,int pressed=-1,int focused=-1);
bool savePng(const Image& image,const S& file);
} // namespace pulse::ui
