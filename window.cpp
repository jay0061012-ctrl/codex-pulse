#include "window.hpp"
#include <dwmapi.h>
#include <stdexcept>
namespace pulse {
using namespace ui;
RECT workArea(HWND h){
    MONITORINFO info{};info.cbSize=sizeof(info);
    if(GetMonitorInfoW(MonitorFromWindow(h,MONITOR_DEFAULTTONEAREST),&info))return info.rcWork;
    RECT r{};SystemParametersInfoW(SPI_GETWORKAREA,0,&r,0);return r;
}
bool visibleHost(HWND h){
    if(!h||!IsWindowVisible(h)||IsIconic(h))return false;
    DWORD cloak=0;
    return FAILED(DwmGetWindowAttribute(h,DWMWA_CLOAKED,&cloak,sizeof(cloak)))||!cloak;
}
void Bitmap::clear(){
    if(dc&&previous)SelectObject(dc,previous);
    if(dib)DeleteObject(dib);
    if(dc)DeleteDC(dc);
    previous=nullptr;dib=nullptr;dc=nullptr;image={};
}
void Bitmap::draw(int w,int h,double scale,const Layout& content){
    if(w<=0||h<=0||w>8192||h>8192)throw std::runtime_error("Invalid surface size");
    if(image.w!=w||image.h!=h||!dc){
        clear();
        BITMAPINFO bi{};auto& hdr=bi.bmiHeader;
        hdr.biSize=sizeof(hdr);hdr.biWidth=w;hdr.biHeight=-h;hdr.biPlanes=1;
        hdr.biBitCount=32;hdr.biCompression=BI_RGB;
        dc=CreateCompatibleDC(nullptr);void* data=nullptr;
        dib=CreateDIBSection(dc,&bi,DIB_RGB_COLORS,&data,nullptr,0);
        if(!dc||!dib||!data){clear();throw std::runtime_error("Cannot create drawing surface");}
        previous=SelectObject(dc,dib);
        image.external=static_cast<uint32_t*>(data);
    }
    render(image,w,h,scale,content.frame,content.hovered,content.pressed,content.focus);
}
bool Bitmap::upload(HWND window,RECT dst,BYTE alpha){
    POINT pt{dst.left,dst.top},zero{};
    SIZE size{image.w,image.h};
    BLENDFUNCTION mix{AC_SRC_OVER,0,alpha,AC_SRC_ALPHA};
    return dc&&UpdateLayeredWindow(window,nullptr,&pt,&size,dc,&zero,0,&mix,ULW_ALPHA);
}
LRESULT CALLBACK Pane::procedure(HWND h,UINT m,WPARAM w,LPARAM l){
    auto p=reinterpret_cast<Pane*>(GetWindowLongPtrW(h,GWLP_USERDATA));
    if(m==WM_NCCREATE){
        p=static_cast<Pane*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);p->hwnd=h;
        SetWindowLongPtrW(h,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(p));
    }
    if(m==WM_NCDESTROY){SetWindowLongPtrW(h,GWLP_USERDATA,0);if(p)p->hwnd=nullptr;return DefWindowProcW(h,m,w,l);}
    if(p){
        if(m==WM_ERASEBKGND)return 1;
        if(m==WM_MOUSEACTIVATE&&(p->role!=Role::Panel||p->isolated_))return MA_NOACTIVATE;
        if(m==WM_NCHITTEST&&(p->role==Role::Notice||p->role==Role::Tip))return HTTRANSPARENT;
        if(p->dispatch)try{return p->dispatch(*p,m,w,l);}catch(...){return 0;}
    }
    return DefWindowProcW(h,m,w,l);
}
Pane::~Pane(){dispatch={};if(hwnd)DestroyWindow(hwnd);}
void Pane::create(bool isolated){
    if(hwnd)return;
    isolated_=isolated;
    auto instance=GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};wc.cbSize=sizeof(wc);wc.lpfnWndProc=procedure;wc.hInstance=instance;
    wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);wc.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(101));
    wc.lpszClassName=L"CodexPulseNativeSurface";
    if(!RegisterClassExW(&wc)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)throw std::runtime_error("Register window class");
    DWORD ex=WS_EX_LAYERED|WS_EX_TOOLWINDOW;
    if(!isolated)ex|=WS_EX_TOPMOST;
    if(role!=Role::Panel||isolated)ex|=WS_EX_NOACTIVATE;
    if(role==Role::Notice||role==Role::Tip)ex|=WS_EX_TRANSPARENT;
    const wchar_t* names[]={L"Codex Pulse",L"Codex Pulse · 状态条",L"Codex Pulse · 悬停详情",L"Codex Pulse · 路由提醒",L"Codex Pulse · 提示"};
    if(!CreateWindowExW(ex,wc.lpszClassName,names[int(role)],WS_POPUP,-20000,-20000,1,1,nullptr,nullptr,instance,this))
        throw std::runtime_error("Create window");
    if(isolated){
        HRGN none=CreateRectRgn(0,0,0,0);
        if(!SetWindowRgn(hwnd,none,FALSE)){DeleteObject(none);throw std::runtime_error("Clip test window");}
    }
}
void Pane::show(RECT r,double dpi,bool repaint,BYTE opacity){
    if(!hwnd)create();
    const bool resized=width(region)!=width(r)||height(region)!=height(r)||scale!=dpi;
    const bool moved=!EqualRect(&region,&r);
    region=r;scale=dpi;
    if(resized||repaint)paint(opacity);
    else if(moved)SetWindowPos(hwnd,nullptr,r.left,r.top,0,0,SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOZORDER);
    if(!isolated_&&!visible()){
        SetWindowPos(hwnd,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_SHOWWINDOW);
    }
}
void Pane::paint(BYTE opacity){
    if(!hwnd||IsRectEmpty(&region))return;
    buffer.draw(width(region),height(region),scale,layout);
    if(!buffer.upload(hwnd,region,opacity))throw std::runtime_error("Layered surface update failed");
    releaseAfter=GetTickCount64()+210;
}
void Pane::releaseIdle(){
    // The compositor holds the presented frame. Keep the staging DIB only
    // for a short burst of wheel, animation or pointer updates.
    if(buffer.image.external&&GetTickCount64()>=releaseAfter)buffer.clear();
}
void Pane::hide(){
    if(hwnd&&visible())ShowWindow(hwnd,SW_HIDE);
    if(!IsRectEmpty(&region)){
        region={};buffer.clear();layout.reset();
        // Hiding an HWND alone retains the compositor's last full-size
        // bitmap. Drop that surface too, while the window is invisible.
        if(hwnd){
            auto flags=GetWindowLongPtrW(hwnd,GWL_EXSTYLE);
            SetWindowLongPtrW(hwnd,GWL_EXSTYLE,flags&~LONG_PTR(WS_EX_LAYERED));
            SetWindowLongPtrW(hwnd,GWL_EXSTYLE,flags);
        }
    }
}
}
