#include "layout.hpp"
#include <shlobj.h>
#include <sstream>
#include <iomanip>
#include <filesystem>
#include <fstream>
#include <ctime>
#include <cwctype>

namespace pulse::ui {
int64_t nowMs(){
    FILETIME ft{};GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER t{};t.LowPart=ft.dwLowDateTime;t.HighPart=ft.dwHighDateTime;
    return static_cast<int64_t>(t.QuadPart / 10000) - 11644473600000LL;
}
S environment(const wchar_t* name){
    DWORD n=GetEnvironmentVariableW(name,nullptr,0);
    S path(n,L'\0');
    if(n){const DWORD got=GetEnvironmentVariableW(name,path.data(),n);if(got<n)path.resize(got);else path.clear();}
    return path;
}
S fromUtf8(const std::string& text){
    int n=MultiByteToWideChar(CP_UTF8,0,text.c_str(),-1,nullptr,0);
    if(n<2)return {};
    S result(n,L'\0');MultiByteToWideChar(CP_UTF8,0,text.c_str(),-1,result.data(),n);result.pop_back();
    return result;
}
S userDirectory(bool local){
    PWSTR folder=nullptr;
    if(SUCCEEDED(SHGetKnownFolderPath(local?FOLDERID_LocalAppData:FOLDERID_Profile,0,nullptr,&folder))){
        S s(folder);CoTaskMemFree(folder);return s;
    }
    return environment(local?L"LOCALAPPDATA":L"USERPROFILE");
}
S dataHome(){
    auto path=environment(L"CODEX_HOME");
    std::error_code ec;
    if(!path.empty()&&std::filesystem::is_directory(path,ec))return path;
    return userDirectory(false)+L"\\.codex";
}
bool writePref(const S& dir,const S& name,const std::string& data){
    if(dir.empty())return false;
    std::error_code ec;
    std::filesystem::create_directories(dir,ec);
    if(ec)return false;
    const S target=dir+L"\\"+name,tmp=target+L".tmp."+std::to_wstring(GetCurrentProcessId());
    std::ofstream file(std::filesystem::path(tmp),std::ios::binary|std::ios::trunc);
    if(!file)return false;
    file.write(data.data(),data.size());file.close();
    if(file&&MoveFileExW(tmp.c_str(),target.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))return true;
    DeleteFileW(tmp.c_str());return false;
}
void Anchor::load(const S& dir,State& s){
    std::ifstream f(std::filesystem::path(dir+L"\\position.txt"));
    int pin=0,bottom=0,x=0,y=0,follow=1;
    if(f.peek()==0xef)f.ignore(3);
    if(!(f>>pin>>bottom>>x>>y))return;
    f>>follow;
    s.pinned=pin==1;s.follow=follow==1;s.bottom=!s.follow&&bottom==1;
    dx=s.follow?0:std::clamp(x,-100000,100000);
    dy=s.follow?0:std::clamp(y,-100000,100000);
}
void Anchor::save(const S& dir,const State& s)const{
    std::ostringstream out;
    out<<s.pinned<<"\r\n"<<s.bottom<<"\r\n"<<dx<<"\r\n"<<dy<<"\r\n"<<s.follow<<"\r\n";
    writePref(dir,L"position.txt",out.str());
}
static S digits(double d,int decimals=1,bool trim=true){
    wchar_t b[96]{};
    swprintf_s(b,L"%.*f",decimals,d);
    S r(b);
    if(trim&&decimals){
        while(!r.empty()&&r.back()=='0')r.pop_back();
        if(!r.empty()&&r.back()=='.')r.pop_back();
    }
    return r;
}
S format(double n){
    if(n<0)return L"—";
    if(n>=1e9)return digits(n/1e9,2)+L"B";
    if(n>=1e6)return digits(n/1e6,2)+L"M";
    if(n>=1e3)return digits(n/1e3)+L"K";
    return digits(n,0);
}
S pct(double n){return n<0?L"—":digits(n)+L"%";}
S rate(double n){return n<=0?L"—":digits(n);}
S timeMs(double n){return n<=0?L"—":n<1000?digits(n,0)+L" ms":digits(n/1000,1,false)+L" s";}
S num(int64_t n){
    S s=std::to_wstring(n);
    for(int pos=int(s.size())-3;pos>(n<0?1:0);pos-=3)s.insert(pos,1,L',');
    return s;
}
static void replace(S& text,const S& find,const S& value){
    for(size_t i=0;(i=text.find(find,i))!=S::npos;i+=value.size())text.replace(i,find.size(),value);
}
S local(int64_t ms,const S& fmt){
    auto sec=static_cast<time_t>(ms/1000);tm t{};
    if(localtime_s(&t,&sec)!=0)return L"—";
    S pattern=fmt;
    if(pattern.find(L'%')==S::npos){
        replace(pattern,L"M 月 d 日",L"%#m 月 %#d 日");
        replace(pattern,L"yyyy",L"%Y");replace(pattern,L"MM",L"%m");replace(pattern,L"dd",L"%d");
        replace(pattern,L"M/",L"%#m/");replace(pattern,L"/d",L"/%#d");
        replace(pattern,L"HH",L"%H");replace(pattern,L"mm",L"%M");replace(pattern,L"ss",L"%S");
    }
    wchar_t b[128]{};std::wcsftime(b,std::size(b),pattern.c_str(),&t);
    return b;
}
S leftTime(int64_t t){
    if(t<=0)return L"待更新";
    S r;
    if(t>=86400)r+=std::to_wstring(t/86400)+L" 天 ";
    if(t>=3600)r+=std::to_wstring(t/3600%24)+L" 时 ";
    return r+(t<60?L"<1 分":std::to_wstring(t/60%60)+L" 分");
}
S model(S m){
    replace(m,L"gpt-",L"GPT-");replace(m,L"-astra",L" Astra");replace(m,L"-sol",L" Sol");replace(m,L"-luna",L" Luna");return m;
}
S planName(S p){
    if(p.empty())return L"Codex";
    if(p==L"prolite")return L"Pro Lite";
    p[0]=std::towupper(p[0]);return p;
}
const WindowLimit* mainLimit(const View& v){
    if(!v.Quota||v.Quota->Values.empty())return nullptr;
    for(auto& x:v.Quota->Values)if(x.Minutes==10080)return &x;
    return &v.Quota->Values.front();
}
bool fresh(const WindowLimit& q,int64_t now){return !q.Reset||q.Reset>now/1000;}

void Layout::reset(){*this=Layout{};}
static Box intersection(Box a,Box b){
    double x=std::max(a.x,b.x),y=std::max(a.y,b.y);
    return {x,y,std::max(0.,std::min(a.x+a.w,b.x+b.w)-x),std::max(0.,std::min(a.y+a.h,b.y+b.h)-y)};
}
void Layout::add(double x,double y,double w,double h,bool showBar){
    port={x,y,w,h};limit=std::max(0.,content.height-h);scroll=std::clamp(scroll,0.,limit);
    const int start=int(frame.hits.size());
    for(auto hit:content.hits){
        hit.box.x+=x;hit.box.y+=y-scroll;
        // Keep the natural coordinates for keyboard navigation. Hit tests
        // are clipped to the viewport independently.
        frame.hits.push_back(std::move(hit));
    }
    for(const auto& op:content.ops){
        if(op.kind!=Op::Line&&(op.b.y+op.b.h<scroll-4||op.b.y>scroll+h+4))continue;
        auto item=op;item.b.x+=x;item.b.y+=y-scroll;
        if(item.clip.w>0){
            item.clip.x+=x;item.clip.y+=y-scroll;
            item.clip=intersection(port,item.clip);
            if(item.clip.w<=0||item.clip.h<=0)continue;
        }else item.clip=port;
        if(item.hit>=0)item.hit+=start;
        frame.ops.push_back(std::move(item));
    }
    thumb={};
    if(showBar&&limit>0&&h>22){
        const double length=std::max(22.,h*h/content.height);
        thumb={w+x+2,y+(h-length)*scroll/limit,4,length};
        frame.rect(thumb.x,thumb.y,thumb.w,thumb.h,0x484951,2);
    }
    if(hovered>=int(frame.hits.size()))hovered=-1;
    if(focus>=int(frame.hits.size()))focus=-1;
}
void Layout::card(double h,bool highlight){
    frame={};frame.height=h;frame.width=content.width;
    add(0,0,frame.width,h,false);
    if(limit>0&&h>22&&!content.hits.empty()&&content.hits.front().action==CloseSide){
        const double length=std::max(14.,(h-16)*h/content.height);
        frame.rect(frame.width-6,8+(h-16-length)*scroll/limit,3,length,0x62636A,1.5);
    }
    if(highlight)frame.rect(1,1,frame.width-2,h-2,None,15,Blue,1);
}
bool Layout::scrollTo(double y){
    double old=scroll;
    scroll=std::clamp(y,0.,limit);hovered=-1;
    return scroll!=old;
}
int Layout::at(double x,double y,bool actionOnly) const{
    for(int i=int(frame.hits.size())-1;i>=0;--i){
        const auto& hit=frame.hits[i];
        if(i>=int(frame.hits.size()-content.hits.size())&&!port.contains(x,y))continue;
        if(hit.box.contains(x,y)&&(!actionOnly||hit.action!=Noop))return i;
    }
    return -1;
}
bool Layout::cycle(int dir){
    int count=int(frame.hits.size());if(!count)return false;
    int i=focus<0?(dir<0?0:count-1):focus;
    for(int n=0;n<count;n++){
        i=(i+dir+count)%count;
        const auto& hit=frame.hits[i];if(hit.action==Noop)continue;
        focus=i;
        if(i>=int(frame.hits.size()-content.hits.size())){
            auto b=hit.box;
            if(b.y<port.y)scrollTo(scroll+b.y-port.y-3);
            else if(b.y+b.h>port.y+port.h)scrollTo(scroll+b.y+b.h-port.y-port.h+3);
        }
        return true;
    }
    return false;
}

void Layout::dashboard(const View& v,const State& state,int64_t now,double height){
    frame={};Canvas& c=frame;c.width=356;c.height=height;
    c.rect(.5,.5,355,height-1,Base,16,0x414246);
    static const wchar_t* titles[]={L"Codex Pulse",L"选择会话",L"用量明细",L"上下文详情",L"面板设置",L"速度详情",L"额度详情",L"模型路由与子代理"};
    auto btn=[&](double x,const S& iconName,Action a,int arg,const S& tip,Color bg,Color fg=Sub){
        if(bg!=None)c.rect(x,13,29,29,bg,8);
        c.hit(x,13,29,29,a,arg,tip);c.icon(x+6,19,17,iconName,fg);
    };
    int page=std::clamp(state.page,0,7);
    if(page)btn(17,L"back",Go,0,L"返回仪表盘",Muted);
    else c.icon(17,19,16,L"pulse",Sub);
    c.text(page?55:41,12,page?183:190,31,titles[page],page?15:16,Text,true);
    btn(246,L"pin",Pin,0,state.pinned?L"取消固定，点击聊天时收起":L"展开后保持面板打开",state.pinned?0x28354A:None,state.pinned?Blue:Sub);
    btn(278,L"more",Go,page==4?0:4,L"面板设置",page==4?Muted:None);
    btn(310,L"min",Collapse,0,L"收起为状态条",Muted);
    auto l=v.Current.get();double top=54;
    if(l&&page==0){
        c.rect(17,54,322,34,Card,8);c.hit(17,54,322,34,Go,1,l->Label()+L"\n点击切换会话 · 自动跟随当前对话");
        c.icon(25,63,15,v.Manual?L"pin":L"target",Blue);
        c.text(47,54,199,34,l->Label(),12,Sub);
        c.text(246,54,67,34,v.Scope(),12,Blue,false,Right);c.icon(317,64,14,L"down",Blue);
        top=100;
    }
    double footer=height-34;
    bool running=l&&l->Running&&now-l->At<900000;
    S status=L"本机只读";
    if(l&&l->At)status=(running?S(L"进行中"):S(L"最近活动"))+L"  ·  "+
        local(l->At,LocalDate(l->At/1000)==LocalDate(now/1000)?L"HH:mm:ss":L"MM/dd HH:mm")+L"  ·  本机";
    c.ellipse(17,footer+12,6,6,running?Green:Dim);
    c.text(29,footer,242,30,status,12,Dim);
    c.hit(291,footer+2,53,25,Refresh,0,L"立即刷新本机数据");c.icon(295,footer+8,13,L"refresh",Sub);
    c.text(312,footer,30,29,L"刷新",12,Sub);
    add(13,top,328,std::max(1.,footer-top),true);
}
} // namespace pulse::ui
