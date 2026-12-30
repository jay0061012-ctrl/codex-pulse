#pragma once
#include "layout.hpp"
#include <functional>
namespace pulse {
inline int width(RECT r){return r.right-r.left;}
inline int height(RECT r){return r.bottom-r.top;}
inline RECT bounds(int x,int y,int w,int h){return {x,y,x+w,y+h};}
inline RECT windowRect(HWND h){RECT r{};if(h)GetWindowRect(h,&r);return r;}
inline POINT cursor(){POINT p{};GetCursorPos(&p);return p;}
inline DWORD windowPid(HWND h){DWORD p{};if(h)GetWindowThreadProcessId(h,&p);return p;}
inline double scaleOf(HWND h){return std::max(1.,(h?GetDpiForWindow(h):GetDpiForSystem())/96.);}
RECT workArea(HWND h);
bool visibleHost(HWND h);
class Bitmap {
    HDC dc{};
    HBITMAP dib{};
    HGDIOBJ previous{};
public:
    ui::Image image;
    Bitmap()=default;
    Bitmap(const Bitmap&)=delete;
    ~Bitmap(){clear();}
    void clear();
    void draw(int w,int h,double scale,const ui::Layout& content);
    bool upload(HWND window,RECT target,BYTE alpha=255);
};
enum class Role { Panel,Mini,Card,Notice,Tip };
struct Pane {
    Role role;
    HWND hwnd{};
    RECT region{};
    double scale=1;
    ui::Layout layout;
    Bitmap buffer;
    ULONGLONG releaseAfter=0;
    std::function<LRESULT(Pane&,UINT,WPARAM,LPARAM)> dispatch;
    explicit Pane(Role k):role(k){}
    ~Pane();
    void create(bool isolated=false);
    void show(RECT r,double dpi,bool repaint=true,BYTE opacity=255);
    void paint(BYTE opacity=255);
    void releaseIdle();
    void hide();
    bool visible()const{return hwnd&&IsWindowVisible(hwnd);}
private:
    bool isolated_{};
    static LRESULT CALLBACK procedure(HWND,UINT,WPARAM,LPARAM);
};
}
