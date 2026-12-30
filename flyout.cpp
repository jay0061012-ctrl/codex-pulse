#include "ui.hpp"

#include <array>
#include <initializer_list>
#include <utility>

namespace pulse::ui {
namespace {

constexpr double pad=19, span=290, right=pad+span;
constexpr Color Paper=0xE3E5EA, Uncached=0xA2A6B2, Thought=0x707783, Reply=0xA8B0BC;
constexpr wchar_t dateTime[]=L"M 月 d 日  HH:mm";
constexpr const wchar_t* titles[]={L"",L"生成速度",L"用量与缓存",L"剩余额度",L"上下文窗口"};

S limitName(int64_t minutes){
    if(minutes==10080)return L"每周额度";
    if(minutes%60==0)return std::to_wstring(minutes/60)+L" 小时额度";
    return std::to_wstring(minutes)+L" 分钟额度";
}

void ring(Canvas& c,double x,double y,double scale,double percent,Color color,Color track){
    const double d=5*scale,pen=2*scale;
    c.ellipse(x-d,y-d,d*2,d*2,None,track,pen);
    if(percent>=99.99)c.ellipse(x-d,y-d,d*2,d*2,None,color,pen);
    else if(percent>0)c.arc(x-d,y-d,d*2,d*2,-90,percent*3.6,color,pen);
}

void heading(Canvas& c,const S& title,const S& meta){
    c.text(pad,17,137,20,title,14,Text,true);
    c.text(right-150,17,150,20,meta,12,Dim,false,Right);
}

// Leave both columns intact for long reset times and seven-digit token counts.
void readout(Canvas& c,const S& value,const S& unit,const S& meta,Color tone=Sub,double reserve=0){
    const double metaWidth=std::clamp(measure(meta,12)+2,reserve,156.);
    const double unitWidth=unit.empty()?0:measure(unit,13)+2;
    const double available=std::max(4.,span-metaWidth-unitWidth-12);
    const double natural=std::max(1.,measure(value,32,true));
    const double size=std::clamp(std::floor(32*(available-2)/natural),20.,32.);
    const double w=std::min(available,natural*size/32+2);
    c.text(pad,45,w,41,value,size,Text,true);
    if(!unit.empty())c.text(pad+w+6,57,unitWidth,29,unit,13,Sub);
    if(!meta.empty())c.text(right-metaWidth,57,metaWidth,29,meta,12,tone,false,Right);
}

void data(Canvas& c,double y,const S& name,const S& value,Color color=Text,Color dot=None){
    const double p=dot==None?0:16;
    if(dot!=None)c.ellipse(pad,y+10,8,8,dot);
    c.text(pad+p,y,104-p,28,name,13,Sub);
    c.text(pad+106,y,span-106,28,value,13,color,true,Right);
}

void third(Canvas& c,double y,int index,const S& name,const S& value){
    const double w=span/3, x=pad+w*index;
    c.text(x,y,w-3,16,name,12,Dim);
    c.text(x,y+20,w-3,21,value,15,Text,true);
}

void mix(Canvas& c,double y,double h,std::initializer_list<std::pair<int64_t,Color>> values){
    double sum=0;
    for(auto [n,color]:values)if(n>0)sum+=static_cast<double>(n);
    if(sum==0){c.rect(pad,y,span,h,Track,h/2);return;}
    double x=pad;
    for(auto [n,color]:values)if(n>0){
        double w=span*static_cast<double>(n)/sum;
        c.rect(pad,y,span,h,color,h/2);
        c.ops.back().clip={x,y,w,h};
        x+=w;
    }
}

// Last valid requests in temporal order. No history-sized allocation for charts.
void plot(Canvas& c,double x,double y,double w,double h,const Log& log,bool smooth){
    std::array<double,28> speeds{};
    const size_t capacity=smooth?speeds.size():24;
    size_t count=0;
    for(auto i=log.Samples.rbegin();i!=log.Samples.rend()&&count<capacity;++i){
        const double speed=i->Speed();
        if(speed>0)speeds[count++]=speed;
    }
    if(smooth){
        for(int dy:{6,34,62})
            for(double dx=0;dx<w-0.1;dx+=4.8)c.rect(x+dx,y+dy-.4,std::min(1.6,w-dx),.8,0x393A3F);
    }
    if(count<2){
        if(!smooth)c.line(x,y+h-6,x+w,y+h-6,Track);
        return;
    }
    auto range=std::minmax_element(speeds.begin(),speeds.begin()+count);
    const double lo=*range.first,hi=*range.second;
    const double delta=smooth?std::max(hi-lo,.01):hi-lo;
    if(!smooth)c.hit(x,y,w,h,Noop,0,L"最近 "+std::to_wstring(count)+L" 个可估算的请求 · "+rate(lo)+L" – "+rate(hi)+L" tok/s",L"",None);
    Op op;
    op.kind=Op::Series;
    op.b={x,y,w,h};
    op.fg=Blue;
    op.bg=smooth?0x155598FF:0x524A8BFE;
    op.pen=smooth?1.8:1.7;
    op.bezier=smooth;
    op.points.reserve(smooth?(count-1)*3+1:count);
    Point prev{};
    for(size_t i=0;i<count;++i){
        const double speed=speeds[count-1-i];
        const double px=(smooth?2:0)+(w-(smooth?8:4))*i/(count-1);
        const double py=hi==lo?h/2:h-6-(speed-lo)*(h-(smooth?12:11))/delta;
        if(smooth&&i){
            const double dx=(px-prev.x)*.35;
            op.points.push_back({prev.x+dx,prev.y});
            op.points.push_back({px-dx,py});
        }
        prev={px,py};
        op.points.push_back(prev);
    }
    c.ops.push_back(std::move(op));
    if(smooth)c.ellipse(x+prev.x-3.25,y+prev.y-3.25,6.5,6.5,Blue,Card,1.5);
    else c.ellipse(x+prev.x-2.5,y+prev.y-2.5,5,5,Blue);
}

double speedPeek(Canvas& c,const Log& log){
    const auto last=log.Samples.empty()?nullptr:&log.Samples.back();
    double peak=0;
    int valid=0;
    for(const auto& s:log.Samples){
        const double speed=s.Speed();
        if(speed>0){peak=std::max(peak,speed);++valid;}
    }
    heading(c,titles[1],last&&last->Wait?L"估算，含等待":L"估算");
    readout(c,rate(last?last->Speed():0),L"tok/s",
            valid?L"最近 "+std::to_wstring(std::min(valid,28))+L" 次请求":L"等待请求",Dim);
    plot(c,20,94,288,68,log,true);
    third(c,174,0,L"会话均速",rate(log.GenSeconds>0?log.GenOutput/log.GenSeconds:0));
    third(c,174,1,L"端到端",rate(log.Elapsed>0?log.FinishedOutput*1000./log.Elapsed:0));
    third(c,174,2,L"峰值速度",rate(peak));
    c.rect(pad,226,span,1,Edge);
    S latency=L"等待首轮完成";
    if(!log.Ttft.empty()){
        auto times=log.Ttft;
        auto mid=times.begin()+times.size()/2;
        std::nth_element(times.begin(),mid,times.end());
        double median=static_cast<double>(*mid);
        if(times.size()%2==0)median=(median+*std::max_element(times.begin(),mid))/2;
        latency=L"P50  "+timeMs(median)+L"   /   最近  "+timeMs(static_cast<double>(log.Ttft.back()));
    }
    c.text(pad,239,62,18,L"首字延迟",13,Sub);
    c.text(pad+62,239,span-62,18,latency,12,Text,false,Right);
    return 257;
}

double usagePeek(Canvas& c,const View& v,const Log& log){
    const auto& t=log.Sum;
    heading(c,titles[2],v.Scope());
    readout(c,format(static_cast<double>(t.Total())),L"tokens",L"",Dim,82);
    c.text(right-82,49,82,16,L"缓存命中率",12,Dim,false,Right);
    c.text(right-82,65,82,21,pct(t.Hit()),16,Blue,true,Right);
    mix(c,98,8,{{t.Cached,Ink},{t.Uncached(),Uncached},{t.Output,Paper}});
    data(c,114,L"缓存读取",num(t.Cached),Text,Ink);
    data(c,142,L"未缓存输入",num(t.Uncached()),Text,Uncached);
    data(c,170,L"输出",num(t.Output),Text,Paper);
    c.rect(pad,210,span,1,Edge);
    third(c,223,0,L"今日用量",format(static_cast<double>(v.Today.Total())));
    third(c,223,1,L"本月用量",format(static_cast<double>(v.Month.Total())));
    third(c,223,2,L"会话请求",num(static_cast<int64_t>(log.Samples.size()))+L" 次");
    return 264;
}

double quotaPeek(Canvas& c,const View& v,int64_t now){
    auto q=mainLimit(v);
    bool ok=q&&fresh(*q,now);
    heading(c,L"账号共享额度",v.Quota?planName(v.Quota->Plan):L"Codex");
    readout(c,ok?pct(q->Remaining):q?L"—":L"-",q?limitName(q->Minutes):L"",
            ok&&q->Reset>0?leftTime(q->Reset-now/1000)+L" 后重置":L"");
    const auto week=v.Forecast?&*v.Forecast:nullptr;
    double y=96;
    if(q&&q->Minutes==10080){
        weekBar(c,pad,y,span,11,ok?q->Remaining:0,week);y+=18;
    }else{
        c.bar(pad,y,span,8,ok?q->Remaining:0,Ink);y+=8;
    }
    y+=6;
    if(week){
        auto burn=[](double p)->S{return p<0?L"-":pct(p);};
        c.text(pad,y,span/2,16,L"本周期已用 "+burn(week->Used),12,Sub);
        c.text(pad+span/2,y,span/2,16,L"本周时间剩余 "+pct(week->Marker),12,Sub,false,Right);
        y+=16;
        c.rect(pad,y+11,span,1,Edge);y+=23;
        const QuotaPeriod recent(v.QuotaTrend,v.Date?v.Date:LocalDate(now/1000));
        third(c,y,0,L"今日消耗",pct(recent.Values.back()));
        third(c,y,1,L"近 7 天日均",pct(recent.Mean));
        third(c,y,2,L"每日预算",L"14.3%");
        y+=49;
        data(c,y,L"预计耗尽",outcome(*week),week->Exhaust>0?Amber:Text);y+=28;
    }
    data(c,y,L"下次重置",ok&&q->Reset>0?local(q->Reset*1000,dateTime):L"—");y+=28;
    c.rect(pad,y+8,span,1,Edge);y+=17;
    for(int minutes:{300,10080}){
        if(q&&q->Minutes==minutes)continue;
        const WindowLimit* other=nullptr;
        if(v.Quota){
            for(const auto& limit:v.Quota->Values)
                if(limit.Minutes==minutes){other=&limit;break;}
        }
        bool current=other&&fresh(*other,now);
        data(c,y,limitName(minutes),current?pct(other->Remaining):other?L"等待更新":L"-",other?Text:Dim);
        y+=28;
        if(current){
            c.bar(pad,y,span,4,other->Remaining,Ink);y+=4;
            if(other->Reset>0){data(c,y,L"重置时间",local(other->Reset*1000,dateTime));y+=28;}
        }
    }
    return y;
}

double contextPeek(Canvas& c,const Log& log){
    const double percent=log.Window>0&&log.Context>0?100.*log.Context/log.Window:-1;
    auto tokens=[](int64_t n)->S{return n>0?format(static_cast<double>(n)):L"—";};
    heading(c,titles[4],model(log.Model));
    readout(c,pct(percent),L"已用",tokens(log.Context)+L" / "+tokens(log.Window)+L" tokens");
    c.bar(pad,98,span,8,percent,percent>85?Amber:Ink);
    data(c,114,L"剩余空间",percent<0?L"—":num(std::max<int64_t>(0,log.Window-log.Context))+L" tokens");
    data(c,142,L"上下文已压缩",num(log.Compressions)+L" 次");
    c.rect(pad,178,span,1,Edge);
    c.text(pad,187,90,20,L"会话步骤",14,Text,true);
    c.text(pad+90,187,span-90,20,std::to_wstring(log.Turns)+L" 轮   ·   "+std::to_wstring(log.Steps())+L" 步",12,Sub,false,Right);
    mix(c,218,6,{{log.Tools(),Ink},{log.Thinking,Thought},{log.Replies,Reply},{log.Users,Paper}});
    data(c,232,L"工具与命令",num(log.Tools()),Text,Ink);
    data(c,260,L"推理步骤",num(log.Thinking),Text,Thought);
    data(c,288,L"模型回复",num(log.Replies),Text,Reply);
    data(c,316,L"用户输入",num(log.Users),Text,Paper);
    return 344;
}

double expand(Canvas& c,double r,double y,const S& title,int page){
    S label=L"展开"+title;
    double w=35+std::ceil(measure(label,12,true)), x=r-w;
    c.rect(x,y,w,30,0x233045,8);
    c.hit(x,y,w,30,Go,page,L"",L"",0x304460);
    c.text(x+9,y,w-33,30,label,12,Blue,true);
    c.icon(r-23,y+8,14,L"arrow",Blue);
    return x;
}
} // namespace

void strip(Canvas& c,const View& v,double width,double height,int pitch,int highlight,bool embedded,int64_t nowMs){
    c.width=width;c.height=height;
    if(!embedded)c.rect(1,(height-32)/2,width-2,32,Card,12,Edge);
    if(pitch<=0)return;
    const double midX=width*.5, midY=height*.5;
    if(highlight>=1&&highlight<=4)
        c.rect(midX+(highlight-3)*pitch,midY-13,pitch,26,0x20FFFFFF,6);
    const double p=pitch<16?pitch-1.:16, t=pitch<16?p:14;
    c.icon(midX-1.5*pitch-p/2,midY-p/2,p,L"pulse",0xD2D2D5);
    c.icon(midX-.5*pitch-t/2,midY-t/2,t,L"token",0xD2D2D5);
    const auto q=mainLimit(v);
    const double quota=q&&fresh(*q,nowMs)?q->Remaining:-1;
    const double scale=p/16;
    ring(c,midX+.5*pitch,midY,scale,quota,quota>=0&&quota<15?Amber:0x337DF6,0x56575C);
    const double x=midX+1.5*pitch;
    const bool alert=v.Alert();
    if(alert||v.FingerprintChanged()){
        const double size=pitch<16?p:17;
        c.icon(x-size/2,midY-size/2,size,L"warning",alert?Red:Amber);
    }else{
        const auto& l=v.Current;
        const double ctx=l&&l->Window>0&&l->Context>0?100.*l->Context/l->Window:-1;
        ring(c,x,midY,scale,ctx,ctx>85?Amber:0xA2A3AA,0x57585D);
        if(v.PreferenceDiffers())c.ellipse(x+3*scale,midY-8*scale,5*scale,5*scale,Amber);
    }
}

void weekBar(Canvas& c,double x,double y,double w,double h,double percent,const Week* week){
    const double barHeight=h>8?6:5;
    c.bar(x,y+9-barHeight/2,w,barHeight,percent,Ink);
    if(!week||w<2)return;
    const double marker=x+std::clamp(w*week->Marker/100.-1,0.,w-2.);
    for(int i=0;i<4;++i)c.rect(marker,y+i*5,2,3,0xFFC76D,.5);
}

S outcome(const Week& w){
    if(w.Used>=100)return L"已耗尽";
    if(w.Stale)return L"等待更新";
    if(w.Rate<0)return L"-";
    return w.Exhaust==0?L"可用至重置":local(w.Exhaust*1000,dateTime);
}

void spark(Canvas& c,double x,double y,double w,double h,const Log& log){
    plot(c,x,y,w,h,log,false);
}

double flyout(Canvas& c,const View& v,int id,int64_t nowMs){
    if(id<1||id>4)return 0;
    c.width=328;
    // The first command remains the outer border so repeat clicks can
    // acknowledge the current card without rebuilding the scroll state.
    const auto bg=c.ops.size();
    c.rect(0,0,c.width,1,Card,16,0x3B3C40);
    const auto& log=v.Current;
    double y=0;
    if(!log){
        c.text(pad,17,span,21,titles[id],15,Text,true);
        y=50+c.note(pad,50,span,v.Desktop?L"正在匹配当前对话的本机记录。":L"正在等待本机会话数据。");
    }else if(id==1)y=speedPeek(c,*log);
    else if(id==2)y=usagePeek(c,v,*log);
    else if(id==3)y=quotaPeek(c,v,nowMs);
    else y=contextPeek(c,*log);
    if(id==4){y+=10;y+=routeLink(c,v,pad,y,span,true);}
    y+=12;
    constexpr int pages[]={0,5,2,6,3};
    constexpr const wchar_t* details[]={L"",L"请求记录",L"用量明细",L"额度记录",L"上下文"};
    double edge=expand(c,right,y,log?details[id]:L"会话列表",log?pages[id]:1);
    if(id==4)edge=expand(c,edge-6,y,L"路由",7);
    S meta=v.Scope();
    if(id==1&&log)meta=model(log->Model);
    if(id==2&&log)meta=L"仅此对话";
    if(id==3&&v.Quota)meta=L"上报于 "+local(v.Quota->At,L"HH:mm");
    c.text(pad,y,edge-pad-5,30,meta,12,Dim);
    c.height=y+30+17;
    c.ops[bg].b.h=c.height;
    return c.height;
}
} // namespace pulse::ui
