using System;
using System.Linq;
using System.Collections.Generic;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Controls.Primitives;
namespace Pulse {
internal partial class Dashboard {
    const double W=356;
    public Border Mini;
    Border full;
    public Border Full {get{EnsurePanel();return full;}}
    ScrollViewer scroll; Grid root;Border top,foot;TextBlock updated;
    public Action Collapse=delegate{},Exit=delegate{},TogglePin=delegate{},Reset=delegate{},Rescan=delegate{},SwitchMode=delegate{},SwitchStart=delegate{};
    public Action<string> Select=delegate{};
    public bool Pinned=false,Bottom=false,AutoStart=false,Follow=true;
    public bool? StartWithCodex=null;
    public Action SwitchCodexStart=delegate{};
    public Action ReadStartupOptions=delegate{};
    public bool Inline;
    int gap;
    public Action SelectInline=delegate{};
    public int Page;
    public View V;
    public Dashboard(){
        Mini=Box(null,Card,12,4,2,Edge);Mini.Language=Lang;
        TextOptions.SetTextRenderingMode(Mini,TextRenderingMode.Grayscale);
        ToolTipService.SetIsEnabled(Mini,false);
    }
    void EnsurePanel(){
        if(full!=null)return;
        root=new Grid();
        root.RowDefinitions.Add(new RowDefinition{Height=GridLength.Auto});root.RowDefinitions.Add(new RowDefinition());root.RowDefinitions.Add(new RowDefinition{Height=GridLength.Auto});
        top=new Border();foot=new Border();
        scroll=new ScrollViewer{Template=ScrollSkin.Value,HorizontalScrollBarVisibility=ScrollBarVisibility.Disabled,VerticalScrollBarVisibility=ScrollBarVisibility.Auto,Padding=new Thickness(0),Margin=new Thickness(12,0,6,0),CanContentScroll=false,PanningMode=PanningMode.VerticalOnly};
        root.Children.Add(top);Grid.SetRow(scroll,1);root.Children.Add(scroll);Grid.SetRow(foot,2);root.Children.Add(foot);
        full=Box(root,Base,16,0,0,"#414246");full.Width=W;full.ClipToBounds=true;
        full.Language=Lang;
        TextOptions.SetTextRenderingMode(full,TextRenderingMode.Grayscale);
    }
    public void Go(int page){
        if(page==4&&Page!=4)ReadStartupOptions();
        Page=page;Render(V);scroll.ScrollToTop();
    }
    public void Render(View v,bool expanded=true){
        if(Page!=7||V==null||V.Current==null||v==null||v.Current==null||
            v.Current.Account!=V.Current.Account||v.Current.Id!=V.Current.Id){
            agentFilter=agentPage=0;
        }
        if(Page!=6||V==null||V.Current==null||v==null||v.Current==null||
            v.Current.Account!=V.Current.Account||v.Current.Id!=V.Current.Id)trendOpen=previousWeek=false;
        V=v;Log l=v==null?null:v.Current;
        MakeStrip();
        // Flyouts and notices use V directly. Drop the inactive page, including
        // action closures that reference the last conversation or quota history.
        if(!expanded){
            if(top!=null&&top.Child!=null){top.Child=foot.Child=null;scroll.Content=null;updated=null;}
            return;
        }
        EnsurePanel();
        var title=Page==0?Row(Icon("pulse",16,Sub),Margin(Txt("Codex Pulse",16,Text,true),8)):
            Row(ActionBox(Icon("back",17),()=>Go(0),"返回仪表盘",Muted,6,6),Margin(Txt(new[]{"","选择会话","用量明细","上下文详情","面板设置","速度详情","额度详情","模型路由与子代理"}[Page],15,Text,true),9));
        var buttons=Row(ActionBox(Icon("pin",17,Pinned?Blue:Sub),TogglePin,Pinned?"取消固定，点击聊天时收起":"展开后保持面板打开",Pinned?"#28354A":"#00000000",6,6),
            Margin(ActionBox(Icon("more",16),()=>Go(Page==4?0:4),"面板设置",Page==4?Muted:"#00000000",6,6),3),
            Margin(ActionBox(Icon("min",17),Collapse,"收起为状态条",Muted,6,6),4));
        var head=Col(Pair(title,buttons));
        if(l!=null&&Page==0){
            var left=new Grid();left.ColumnDefinitions.Add(new ColumnDefinition{Width=GridLength.Auto});left.ColumnDefinitions.Add(new ColumnDefinition());
            left.Children.Add(Margin(Icon(v.Manual?"pin":"target",15,Blue),0,0,7));
            var label=Txt(l.Label,12,Sub);Grid.SetColumn(label,1);left.Children.Add(label);
            var sub=Pair(left,Row(Margin(Txt(v.Scope,11.5,Blue),8,0,4),Icon("down",14,Blue)));
            head.Children.Add(Margin(ActionBox(sub,()=>Go(1),l.Label+"\n点击切换会话 · 自动跟随当前对话",Card,8,8),0,12));
        }
        top.Child=Margin(head,16,12,16,12);
        var c=new StackPanel();
        if(Page==7&&v!=null)RoutingDetails(c);
        else if(Page==4)Settings(c);
        else if(Page==1&&v!=null)Sessions(c);
        else if(l==null){
            c.Children.Add(Tile(Heading("pulse",v==null?"正在读取本机统计":v.Desktop?"等待当前对话":"等待会话数据",Dot(Blue)),Margin(Note(v==null?"正在检查本地 Codex 记录…":v.Desktop?"当前对话还没有匹配到本机记录。匹配后会自动显示模型和用量。":"尚无本机会话记录。"),0,12)));
            if(v!=null&&v.Choices.Count>0)c.Children.Add(More("选择会话",()=>Go(1),"手动选择会话"));
            if(v!=null)c.Children.Add(RoutingLink(false));
        }else switch(Page){
            case 2:Usage(c,l);break;
            case 3:ContextDetails(c,l);break;
            case 5:SpeedDetails(c,l);break;
            case 6:QuotaDetails(c);break;
            default:c.Children.Add(RoutingLink(false));c.Children.Add(SpeedCard(l));c.Children.Add(UsageCard(l));c.Children.Add(QuotaCard());c.Children.Add(ContextCard(l));break;
        }
        if(v!=null&&v.Errors>0)c.Children.Add(Margin(Note(v.Errors+" 条记录或文件暂时无法读取，统计可能不完整。",12,Amber),4,4,4,8));
        double offset=scroll.VerticalOffset;scroll.Content=c;if(offset>0)scroll.ScrollToVerticalOffset(offset);
        updated=Txt("",12,Dim);UpdateClock();
        foot.Child=Margin(Pair(Row(Margin(Dot(l!=null&&l.Running?Green:Dim,6),0,0,6),updated),
            ActionBox(Row(Icon("refresh",13,Sub),Margin(Txt("刷新",11.5,Sub),4)),Rescan,"立即刷新本机数据")),16,2,11,7);
    }
    public void UpdateClock(){
        if(updated==null)return;Log l=V==null?null:V.Current;
        if(l==null||l.At==0){updated.Text="本机只读";return;}
        string status=l.Running&&(Now-l.At<900000)?"进行中":"最近活动";
        updated.Text=status+"  ·  "+Local(l.At,Local(l.At,"yyyyMMdd")==DateTime.Now.ToString("yyyyMMdd")?"HH:mm:ss":"MM/dd HH:mm")+"  ·  本机";
    }
    static FrameworkElement More(string text,Action a,string tip){return ActionBox(Row(Txt(text,11.8,Blue,true),Margin(Icon("right",13,Blue),2)),a,tip,"#00000000",3,2);}
    Border SpeedCard(Log l){
        Sample last=l.Samples.LastOrDefault();
        double avg=l.GenSeconds>0?l.GenOutput/l.GenSeconds:0,peak=l.Samples.Select(s=>s.Speed).DefaultIfEmpty().Max();
        double e2e=l.Elapsed>0?l.FinishedOutput*1000.0/l.Elapsed:0;
        List<long> sorted=l.Ttft.OrderBy(x=>x).ToList();int n=sorted.Count;
        double median=n==0?0:(sorted[n/2]+sorted[(n-1)/2])/2.0;
        var hero=Row(Txt(Rate(last==null?0:last.Speed),31,Text,true),Margin(Txt("tok/s",14,Sub),6,10));
        string hint=last==null||last.Seconds<=0?"等待数据":last.Wait?"估算 · 含等待":"估算";
        return Tile(Heading("pulse","生成速度",Page==5?Txt(hint,12,Blue):More(hint,()=>Go(5),"查看测速口径与最近请求")),
            Margin(Pair(hero,Spark(l)),0,4),Div(8),
            Cells(Stat("会话均速",Rate(avg),"tok/s"),Stat("端到端",Rate(e2e),"tok/s")),
            Margin(Cells(Stat("首字 P50 / 最近",TimeMs(median)+" / "+TimeMs(l.Ttft.LastOrDefault()),null,null,13.5),Stat("峰值速度",Rate(peak),"tok/s",null,13.5)),0,8));
    }
    Border UsageCard(Log l){
        var t=l.Sum;
        var b=Tip(Row(Txt(Format(t.Total),27,Text,true),Margin(Txt("tokens",13,Sub),6,7)),N(t.Total)+" tokens · 本会话累计");
        return Tile(Heading("token","本对话用量",More("用量明细",()=>Go(2),"查看本月每日用量")),
            Margin(Pair(b,Txt("缓存命中 "+Pct(t.Hit),12,Sub)),0,5),
            Margin(Mix(new[]{t.Cached,t.Uncached,t.Output},new[]{Ink,"#999DA8","#D3D6DF"}),0,8,0,12),
            Cells(Tip(Stat("缓存读取",Format(t.Cached),null,Ink),N(t.Cached)),Tip(Stat("未缓存输入",Format(t.Uncached),null,"#999DA8"),N(t.Uncached)),Tip(Stat("输出",Format(t.Output),null,"#D3D6DF"),N(t.Output))),
            Div(8),Cells(Tip(Stat("今日",Format(V.Today.Total),"tokens"),N(V.Today.Total)),Tip(Stat("本月",Format(V.Month.Total),"tokens"),N(V.Month.Total))));
    }
    WindowLimit MainLimit(){
        if(V==null||V.Quota==null)return null;
        var a=V.Quota.Values;return a.FirstOrDefault(x=>x.Minutes==10080)??a.FirstOrDefault();
    }
    static bool Fresh(WindowLimit x){return x.Reset==0||x.Reset>Now/1000;}
    static string LimitName(long m){return m==300?"5 小时额度":m==10080?"每周额度":m%60==0?m/60+" 小时额度":m+" 分钟额度";}
    FrameworkElement LimitRow(long m){
        var x=V.Quota==null?null:V.Quota.Values.FirstOrDefault(window=>window.Minutes==m);bool ok=x!=null&&Fresh(x);
        var name=Row(Icon(m==300?"clock":"cal",15,Sub),Margin(Txt(LimitName(m),12.5,Sub),6));
        if(!ok)return Pair(name,Txt(x==null?"-":"等待更新",12,Dim));
        string col=x.Remaining<15?Amber:Ink;
        var num=Row(Txt(x.Reset>0?Left(x.Reset-Now/1000)+" 后重置":"",11.5,Blue),Margin(Txt(x.Remaining.ToString("0.#")+"%",15,Text,true),8));
        var r=Col(Pair(name,num),Margin<FrameworkElement>(m==10080?WeekBar(x.Remaining,V.Forecast,7):Bar(x.Remaining,col,6),0,6));
        if(m==10080&&V.Forecast!=null){
            var w=V.Forecast;
            r.Children.Add(Margin(Pace(w),0,4));
            r.Children.Add(Margin(Pair(Txt("今日消耗 "+Burn(w.Today),12,Sub),Txt("预计耗尽  "+Outcome(w),12,w.Exhaust>0?Amber:Text)),0,7));
        }
        return Tip(r,x.Reset>0?Local(x.Reset*1000,"yyyy-MM-dd HH:mm:ss")+" 重置":"无重置时间");
    }
    Border QuotaCard(){
        string plan=V.Quota!=null?V.Quota.Plan:"";
        var c=Col(Heading("quota","账号共享额度",Page==6?Txt(PlanName(plan),12,Blue):More(plan==""?"详情":PlanName(plan),()=>Go(6),"查看额度记录与重置时间")),
            Margin(LimitRow(300),0,12),Margin(LimitRow(10080),0,12));
        if(V.Quota!=null)foreach(var x in V.Quota.Values.Where(x=>x.Minutes!=300&&x.Minutes!=10080))c.Children.Add(Margin(LimitRow(x.Minutes),0,10));
        return Tile(c);
    }
    Border ContextCard(Log l){
        double p=l.Window>0&&l.Context>0?100.0*l.Context/l.Window:-1;
        var right=Txt(Model(l.Model),12,Sub);right.MaxWidth=175;
        return Tile(Heading("pie","上下文窗口",right),
            Margin(Pair(Row(Txt(Pct(p),25,Text,true),Margin(Txt("已用",12,Sub),6,6)),
                Tip(Txt((l.Context>0?Format(l.Context):"—")+" / "+(l.Window>0?Format(l.Window):"—")+" tokens",12,Sub),N(l.Context)+" / "+N(l.Window))),0,6),
            Margin(Bar(p,p>=85?Amber:Blue),0,7,0,8),
            Pair(Txt(l.Turns+" 轮  ·  "+l.Steps+" 步  ·  已压缩 "+N(l.Compressions)+" 次",12.5,Sub),Page==3?Txt("估算",12,Dim):More("步骤明细",()=>Go(3),"查看上下文与工具分布")));
    }
    void Sessions(StackPanel c){
        c.Children.Add(Margin(ActionBox(Pair(Txt("跟随当前对话",13,Blue,true),Icon(!V.Manual?"check":"target",18,Blue)),()=>{Select("");Go(0);},"跟随当前窗口的对话","#253143",12,12),0,0,0,8));
        c.Children.Add(Margin(Note(V.Desktop?"本窗口的对话池 · "+V.Choices.Count+" 条\n锁定只在当前对话生效。切到其他对话时，面板会跟随切换。":"当前显示本机最近的对话。"),5,3,5,12));
        foreach(var x in V.Choices){
            var l=x;
            var title=Pair(Txt(l.Label,13,Text,true),V.Current!=null&&l.Id==V.Current.Id?Icon("check",16,Blue):Icon("pin",15,Dim));
            var meta=Txt(Local(l.At,"MM/dd HH:mm")+"   ·   "+Model(l.Model)+"   ·   "+Format(l.Sum.Total)+" tokens",11.5,Dim);
            c.Children.Add(Margin(ActionBox(Col(title,Margin(meta,0,5)),()=>{Select(l.Id);Go(0);},l.Label,Card,12,12),0,0,0,6));
        }
    }
    static Grid Item(string label,string value,string color=Text){return Margin(Pair(Txt(label,12.5,Sub),Txt(value,13,color,true)),0,4,0,4);}
    void Usage(StackPanel c,Log l){
        Tokens t=l.Sum;
        c.Children.Add(Tile(Heading("token","本会话",Txt(Format(t.Total)+" tokens",14,Blue,true)),Div(),Item("缓存读取",N(t.Cached)),Item("未缓存输入",N(t.Uncached)),Item("输出（含推理）",N(t.Output)),Item("其中推理输出",N(t.Reason)),Div(),Item("全部请求",N(l.Samples.Count)),Item("合计",N(t.Total)),Item("缓存命中率",Pct(t.Hit))));
        var days=Col(Heading("cal",V.Date.ToString("yyyy 年 M 月"),Txt(Format(V.Month.Total)+" tokens",14,Blue,true)),Div());
        long max=V.Days.Values.Select(d=>d.Total).DefaultIfEmpty().Max();
        foreach(var kv in V.Days.Reverse()){
            days.Children.Add(Item(kv.Key==V.Date?"今天":kv.Key.ToString("MM/dd"),N(kv.Value.Total)));
            days.Children.Add(Margin(Bar(max>0?100.0*kv.Value.Total/max:0,Blue,5),0,2,0,8));
        }
        days.Children.Add(Margin(Note("只统计这条对话，按本地日期汇总。账号总量可在额度详情查看。"),0,8));c.Children.Add(Tile(days));
    }
    void ContextDetails(StackPanel c,Log l){
        c.Children.Add(ContextCard(l));
        c.Children.Add(RoutingLink(false));
        c.Children.Add(Tile(Heading("chart","会话步骤",Txt(l.Steps+" 步",13,Sub)),Margin(Mix(new long[]{l.Tools,l.Replies,l.Users,l.Thinking},new[]{"#B8BDCA","#4789FF",Green,"#767982"},10),0,15,0,8),
          Item("工具与命令",N(l.Tools),"#C4CAD6"),Item("模型回复",N(l.Replies),Blue),Item("用户输入",N(l.Users),Green),Item("推理步骤",N(l.Thinking),"#BABDC4"),Div(),Item("命令 / 文件修改",N(l.Commands)),Item("MCP 调用",N(l.Mcp)),Item("其他工具",N(l.Other))));
        Tokens t=l.Last;
        c.Children.Add(Tile(Heading("pie","最近请求构成",Txt(Format(t.Total)+" tokens",13,Blue)),Margin(Mix(new[]{t.Cached,t.Uncached,t.Output},new[]{Blue,Green,Sub}),0,14,0,8),
            Item("缓存读取",N(t.Cached),Blue),Item("未缓存输入",N(t.Uncached),Green),Item("输出",N(t.Output)),Item("缓存命中率",Pct(t.Hit)),Div(),
            Note("上下文用最近请求的输入和输出总量估算。步骤按本会话完成事件计数，无法从日志精确区分系统提示、技能等各自占用的 Token。")));
    }
    void SpeedDetails(StackPanel c,Log l){
        c.Children.Add(SpeedCard(l));
        c.Children.Add(Tile(Note("有起始时间时，从首次推理或回复开始计到请求结束。否则从上个工具或用量事件起算，包含等待。数值含推理输出，无法代表精确的流式解码速度。",12.5,Sub),Div(),
            Note("首字延迟读取已完成轮次的 TTFT。端到端速度等于已完成轮次的输出除以总耗时，包含工具等待。未完成首轮时显示 —。",12.5,Sub)));
        var a=Col(Heading("pulse","最近请求",Txt("输出  /  tok/s",12,Sub)),Div());
        foreach(var v in l.Samples.AsEnumerable().Reverse().Take(18))a.Children.Add(Item(Local(v.At,"HH:mm:ss")+(v.Wait?"  ·  含等待":""),N(v.T.Output)+"  /  "+Rate(v.Speed)));
        c.Children.Add(Tile(a));
    }
    void QuotaDetails(StackPanel c){
        c.Children.Add(QuotaCard());
        var w=V.Forecast;
        var days=Col(Heading("cal","每日额度消耗",Txt("占周额度比例",12,Dim)),Margin(TrendSection(),0,10));
        if(w!=null){
            days.Children.Add(Div(9));
            foreach(var day in w.Daily.Reverse()){
                days.Children.Add(Item(day.Key==V.Date?"今天":day.Key.ToString("M 月 d 日"),Burn(day.Value)));
                days.Children.Add(Margin(Bar(day.Value,day.Value>100.0/7?Amber:Ink,5),0,3,0,8));
            }
            days.Children.Add(Item("日均消耗",Burn(w.Rate)));
            days.Children.Add(Margin(Note("柱状明细按本轮重置周期统计。账号额度条上的黄色虚线表示本周剩余时间。"),0,8));
            days.Children.Add(Margin(Note("日均按最近 24 小时估算。记录不足 2 小时或超过 3 小时未更新时暂停预测。"),0,6));
        }
        c.Children.Add(Tile(days));
        var b=Col(Heading("clock","重置时间",Txt("本地时间",12,Sub)),Div());
        if(V.Quota!=null){
            foreach(var limit in V.Quota.Values)b.Children.Add(Item(LimitName(limit.Minutes),limit.Reset>0?Local(limit.Reset*1000,"MM/dd  HH:mm"):"—"));
            b.Children.Add(Item("记录时间",Local(V.Quota.At,"MM/dd  HH:mm:ss")));
        }
        b.Children.Add(Margin(Note("显示同账号最近一次 Codex 额度快照。窗口到期后等待下一次上报，不自动推算为满额。缺少额度数据时显示「-」。"),0,10));c.Children.Add(Tile(b));
        c.Children.Add(Tile(Heading("token","本机账号总量",Txt("全部对话",12,Dim)),Div(),
            Item("今日",N(V.AccountToday.Total)+" tokens"),Item("本月",N(V.AccountMonth.Total)+" tokens"),
            Margin(Note("含本机同账号的其他对话、归档、命令行和子任务。与单条对话的用量分开统计。"),0,8)));
    }
    void Settings(StackPanel c){
        c.Children.Add(Tile(Heading("target","停靠位置",Txt(Follow?"自动对齐":"可拖动",11.5,Dim)),Div(),
            Cells(ActionBox(Txt("模型栏左侧",13,Follow?Blue:Sub,true),SelectInline,"对齐模型选择栏左侧",Follow?"#29364A":Card,10,8),
            ActionBox(Txt("窗口右侧",13,!Follow&&!Bottom?Blue:Sub,true),()=>{if(Bottom)SwitchMode();else Reset();},"靠近右边缘",!Follow&&!Bottom?"#29364A":Card,10,8),
            ActionBox(Txt("窗口底部",13,!Follow&&Bottom?Blue:Sub,true),()=>{if(!Bottom)SwitchMode();else Reset();},"靠近底部中央",!Follow&&Bottom?"#29364A":Card,10,8)),
            Margin(Note(Follow?"图标紧靠模型栏左侧。空间不足时会缩小间距，无法定位时暂时隐藏，恢复后自动归位。":"收起后可拖动状态条，位置会自动保存。"),0,10)));
        c.Children.Add(Tile(ActionBox(Pair(Txt("展开后保持打开"),Txt(Pinned?"开":"关",13,Blue)),TogglePin,"切换固定状态",Card,1,8),Div(6),
            ActionBox(Pair(Txt("随 Codex 启动"),Txt(StartWithCodex==null?"未确认":StartWithCodex==true?"开":"关",13,Blue)),SwitchCodexStart,"打开 Codex 时自动启动仪表盘",Card,1,8),
            Div(6),ActionBox(Pair(Txt("登录 Windows 后启动"),Txt(AutoStart?"开":"关",13,Blue)),SwitchStart,"仅控制 Codex Pulse",Card,1,8),
            Div(6),ActionBox(Pair(Txt("退出 Codex Pulse",13,"#FDA4A4"),Icon("close",16,Sub)),Exit,"关闭面板并退出后台进程",Card,1,8)));
            c.Children.Add(Tile(Heading("info","本机统计",Txt("v2.9.6",12,Dim)),Div(),
            Note("根据本机 Codex 桌面日志中的窗口和对话编号匹配会话记录。不读取凭据，不向网络发送数据。",12.5,Sub),
            Margin(Note("悬停查看数据，右键图标可打开总览和设置。随 Codex 静默启动，不显示托盘图标。"),0,10)));
    }
}
}


