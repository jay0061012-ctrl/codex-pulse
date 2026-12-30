#include "ui.hpp"
#include <array>

namespace pulse::ui {
namespace {
struct Portion { const wchar_t* label; int64_t count; Color color; };
std::array<Portion,3> parts(const Tokens& t){
    return {{{L"缓存读取",t.Cached,0x86B2F1},
             {L"未缓存输入",t.Uncached(),0x88CEBC},
             {L"输出",t.Output,0xEDC08B}}};
}

constexpr Color Surface=0x222325,Hairline=0x38393D;
constexpr double Pad=12;

// Prefer a smaller, readable figure. Exceptionally long counts take their
// own line so the primary number never disappears behind an ellipsis.
double fontFor(const TextMetrics& m,const S& text,double room,double size){
    return std::min(size,std::floor(size*(room-2)/std::max(1.,m.width(text,size,true))*2)/2);
}

double headline(Canvas& c,const TextMetrics& m,int64_t count,double right,double y,double size,bool preview=false){
    const S total=num(count);
    const double unit=std::ceil(m.width(L"tokens",12))+2;
    const double room=right-Pad-unit-5;
    const bool ownLine=m.width(total,12,true)>room-2;
    const double available=ownLine?right-Pad:room;
    const double font=fontFor(m,total,available,size);
    const double w=std::min(available,std::ceil(m.width(total,font,true))+2);
    if(preview&&ownLine)y=2;
    c.text(Pad,y,w,24,total,font,Text,true);
    c.text(ownLine?Pad:Pad+w+3,ownLine?y+21:y+(font-12)*.30,unit,ownLine?16:24,L"tokens",12,Sub);
    return y+(ownLine?40:24);
}
}

// The transparent input target follows the native button row. Only the fine
// ring is painted. A hover changes the stroke, never the target or its size.
void sideRing(Canvas& c,const SideUsage* usage,double size,bool highlight){
    c.width=c.height=size;
    // The adjacent plus, permissions and microphone glyphs are 12–14 DIP.
    const double outer=std::min(13.,size-2),stroke=highlight?2.:1.55;
    const double d=outer-stroke,x=(size-d)/2;
    // Keep the empty state legible on both light and dark composers.
    c.ellipse(x,x,d,d,None,0x888B94,stroke);
    if(!usage||!usage->Requests||usage->Sum.Total()<=0)return;
    double start=-90;
    for(const auto& p:parts(usage->Sum))if(p.count>0){
        const double sweep=360.*p.count/usage->Sum.Total();
        c.arc(x,x,d,d,start,sweep,p.color,stroke);
        c.ops.back().flatEnds=true;
        start+=sweep;
    }
}

double sideCard(Canvas& c,const SideUsage* usage,double width,bool details,bool below){
    c.width=width;
    const double right=width-Pad,span=right-Pad;
    TextMetrics metrics;
    const auto bg=c.tile(0,0,width,Surface,details?12:9);
    c.ops[bg].fg=Hairline;
    const double top=details?8:6;
    double y=top;
    if(!details){
        // Keep the preview a single quiet line for typical counts. The
        // whole line, including the chevron, is a shortcut to the details.
        c.hit(1,1,width-2,34,ExpandSide,0,L"",L"",0x2A2B2E);
        const auto hot=c.ops.size()-1;
        if(usage)y=headline(c,metrics,usage->Sum.Total(),right-18,y,15,true);
        else{
            c.text(Pad,y,span-18,24,L"正在匹配侧聊",12,Sub);
            y+=24;
        }
        c.height=std::min(44.,y+top);
        c.hits.back().box.h=c.ops[hot].b.h=c.height-2;
        c.icon(right-12,(c.height-14)/2,14,below?L"down":L"up",Sub);
        c.end(bg,c.height);
        return c.height;
    }
    c.hit(width-32,6,26,26,CloseSide);
    c.icon(width-26,12,14,L"close",Dim);
    if(!usage){
        y+=c.note(Pad,11,span-18,L"正在匹配侧聊记录",12,Sub)+5;
    }else if(!usage->Requests){
        y=headline(c,metrics,0,right-20,y,19);
        c.text(Pad,y,span,20,L"尚无用量记录",12,Sub);
        y+=20;
    }else{
        const auto& t=usage->Sum;
        y=headline(c,metrics,t.Total(),right-20,y,19)+6;
        const auto rows=parts(t);
        // The breakdown shares a single baseline. Suppress the percentage
        // column as a unit before a long value can squeeze the labels.
        const double valueRoom=span-80;
        bool shares=t.Total()>0;
        for(const auto& p:rows)
            if(metrics.width(num(p.count),12,true)+50>valueRoom)shares=false;
        double x=Pad;
        for(const auto& p:rows)if(p.count>0){
            const double w=span*p.count/t.Total();
            c.rect(Pad,y,span,3,p.color,1.5);
            c.ops.back().clip={x,y,w,3};x+=w;
        }
        if(!t.Total())c.rect(Pad,y,span,3,Track,1.5);
        y+=10;
        for(const auto& p:rows){
            const S count=num(p.count);
            c.ellipse(Pad,y+7.5,5,5,p.color);
            c.text(Pad+12,y,64,20,p.label,12,Sub);
            const bool stack=metrics.width(count,12,true)>valueRoom-2;
            if(stack)y+=16;
            const double w=stack?span:valueRoom-(shares?48:0);
            c.text(right-w-(shares?48:0),y,w,20,count,fontFor(metrics,count,w,12),Text,true,Right);
            if(shares)c.text(right-42,y,42,20,pct(100.*p.count/t.Total()),12,Dim,false,Right);
            y+=20;
        }
        y+=6;c.line(Pad,y,right,y,Hairline);y+=6;
        const S requests=num(usage->Requests),last=num(usage->Last.Total()),hit=pct(t.Hit());
        const bool hasContext=usage->Context>0&&usage->Window>0;
        const double context=hasContext?100.*usage->Context/usage->Window:0;
        const S used=hasContext?pct(context):L"";
        auto metric=[&](double x0,double w,const S& label,const S& value,Color fg=Sub){
            const double labelW=metrics.width(label,12)+2;
            const double room=w-labelW-4;
            c.text(x0,y,labelW,20,label,12,Dim);
            c.text(x0+w-room,y,room,20,value,fontFor(metrics,value,room,12),fg,true,Right);
        };
        const double col=(span-16)/2;
        const bool paired=col>=90&&metrics.width(requests,12,true)+44<=col-8&&
            metrics.width(last,12,true)+56<=col+8&&metrics.width(used,12,true)+44<=col+8;
        const double leftW=paired?col-8:span,rightW=paired?col+8:span;
        metric(Pad,leftW,L"请求数",requests);
        if(!paired)y+=20;
        metric(right-rightW,rightW,L"最近请求",last);y+=20;
        metric(Pad,leftW,L"命中率",hit);
        if(hasContext){
            if(!paired)y+=20;
            metric(right-rightW,rightW,L"上下文",used,context>85?Amber:Sub);
        }
        y+=20;
    }
    c.height=y+8;
    c.end(bg,c.height);
    return c.height;
}
} // namespace pulse::ui
