using System;
using System.Linq;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Shapes;
using System.Windows.Automation;
namespace Pulse {
internal partial class Dashboard {
    public const int FlyWidth=328;
    public Action<int> Details=delegate{};
    readonly Border[] chips=new Border[4];
    static readonly string[] ChipTitles={"生成速度","用量与缓存","剩余额度","上下文窗口"};
    int highlighted;
    int drawnPitch;
    double drawnQuota,drawnContext;
    bool drawnAlert,drawnFingerprint,drawnPreference;
    public int StripLevel {get{return 4;}}
    public int Pitch {get{return !Inline?28:Math.Min(26,Math.Max(8,(gap-2)/4));}}
    static string PlanName(string p){return p=="prolite"?"Pro Lite":string.IsNullOrEmpty(p)?"Codex":char.ToUpperInvariant(p[0])+p.Substring(1);}
    public void Fit(int room){
        if(room==gap&&Mini.Child!=null)return;
        gap=room;Inline=room>0;
        Mini.BorderThickness=new Thickness(Inline?0:1);
        Mini.Background=C(Inline?"#01000000":Card);Mini.Padding=Inline?new Thickness(0):new Thickness(4,2,4,2);
        Mini.CornerRadius=new CornerRadius(Inline?0:12);MakeStrip();
    }
    static FrameworkElement Ring(double percent,string ink,string track){
        var frame=new Grid{Width=16,Height=16,VerticalAlignment=VerticalAlignment.Center};
        frame.Children.Add(new Ellipse{Width=12,Height=12,Stroke=C(track),StrokeThickness=2});
        if(percent<=0)return frame;
        if(percent>=99.99){frame.Children.Add(new Ellipse{Width=12,Height=12,Stroke=C(ink),StrokeThickness=2});return frame;}
        double a=percent*Math.PI/50;
        var arc=new PathFigure{StartPoint=new Point(8,3)};
        arc.Segments.Add(new ArcSegment(new Point(8+5*Math.Sin(a),8-5*Math.Cos(a)),new Size(5,5),0,percent>50,SweepDirection.Clockwise,true));
        frame.Children.Add(new Path{Data=new PathGeometry(new[]{arc}),Stroke=C(ink),StrokeThickness=2,StrokeStartLineCap=PenLineCap.Round,StrokeEndLineCap=PenLineCap.Round});
        return frame;
    }
    void MakeStrip(){
        Log l=V==null?null:V.Current;WindowLimit q=MainLimit();
        double quota=q!=null&&Fresh(q)?q.Remaining:-1,ctx=l!=null&&l.Window>0&&l.Context>0?100.0*l.Context/l.Window:-1;
        bool alert=V!=null&&V.Alert,stamp=!alert&&V!=null&&V.FingerprintChanged;
        bool preference=!alert&&!stamp&&V!=null&&V.PreferenceDiffers;
        // The warning replaces the context ring. Keep its bitmap until a
        // visible property changes, even if the underlying counters advance.
        if(alert||stamp)ctx=-1;
        if(Mini.Child!=null&&Pitch==drawnPitch&&quota==drawnQuota&&ctx==drawnContext&&
            alert==drawnAlert&&stamp==drawnFingerprint&&preference==drawnPreference)return;
        var row=Row();row.HorizontalAlignment=HorizontalAlignment.Center;
        var items=new[]{Icon("pulse",16,"#D2D2D5"),Icon("token",14,"#D2D2D5"),Ring(quota,quota>=0&&quota<15?Amber:"#337DF6","#56575C"),Ring(ctx,ctx>85?Amber:"#A2A3AA","#57585D")};
        string[] names=(string[])ChipTitles.Clone();
        if(alert){items[3]=Icon("warning",17,Red);names[3]="模型、运行模式或思考强度存在差异";}
        else if(stamp){items[3]=Icon("warning",17,Amber);names[3]="后端指纹变化，无法据此判断是否换了模型";}
        else if(preference){
            var icon=new Grid{Width=16,Height=16};
            icon.Children.Add(items[3]);
            icon.Children.Add(new Ellipse{Width=5,Height=5,Fill=C(Amber),HorizontalAlignment=HorizontalAlignment.Right,VerticalAlignment=VerticalAlignment.Top});
            items[3]=icon;names[3]="上下文窗口 · 发送前提醒，当前选择与固定值不同";
        }
        for(int i=0;i<4;i++){
            UIElement icon=items[i];
            if(Pitch<16)icon=new Viewbox{Width=Pitch-1,Height=Pitch-1,Stretch=Stretch.Uniform,Child=icon};
            var b=Box(icon,"#01000000",6);b.Height=26;b.Width=Pitch;
            AutomationProperties.SetName(b,names[i]);chips[i]=b;row.Children.Add(b);
        }
        drawnPitch=Pitch;drawnQuota=quota;drawnContext=ctx;drawnAlert=alert;drawnFingerprint=stamp;drawnPreference=preference;
        Mini.Child=row;Highlight(highlighted);
    }
    public void Highlight(int id){
        highlighted=id;
        for(int i=0;i<chips.Length;i++)if(chips[i]!=null)chips[i].Background=C(i+1==id?"#20FFFFFF":"#01000000");
    }
    static string Exact(long value){return N(value)+" tokens";}
    static FrameworkElement HeadingLine(string title,string meta){
        var txt=Txt(meta,12,Dim);txt.MaxWidth=150;
        return Pair(Txt(title,14,Text,true),txt);
    }
    static StackPanel Readout(string value,string unit){
        return Row(Txt(value,32,Text,true),Margin(Txt(unit,13,Sub),8,12));
    }
    static FrameworkElement DataLine(string label,string value,string tone=Text){
        var line=Pair(Txt(label,13,Sub),Txt(value,13,tone,true));line.Height=28;return line;
    }
    static FrameworkElement LeftRight(string label,string value,string dot){
        var line=Pair(Row(Margin(Dot(dot,8),0,0,8),Txt(label,13,Sub)),Txt(value,13,Text,true));line.Height=28;return line;
    }
    static FrameworkElement Third(string name,string value){
        return Col(Txt(name,12,Dim),Margin(Txt(value,15,Text,true),0,4));
    }
    static FrameworkElement WeekMarker(){
        var line=Col();line.VerticalAlignment=VerticalAlignment.Center;
        for(int i=0;i<4;i++){
            var dash=Box(null,"#FFC76D",.5);dash.Height=3;dash.Width=2;
            line.Children.Add(Margin(dash,0,i==0?0:2));
        }
        return line;
    }
    static FrameworkElement WeekBar(double percent,Week week,double height){
        var grid=new Grid{Height=18};
        var track=Bar(percent,Ink,height>8?6:5);
        track.VerticalAlignment=VerticalAlignment.Center;grid.Children.Add(track);
        if(week!=null){
            var guide=new Grid();
            guide.ColumnDefinitions.Add(new ColumnDefinition{Width=new GridLength(week.Marker,GridUnitType.Star)});
            guide.ColumnDefinitions.Add(new ColumnDefinition{Width=new GridLength(100-week.Marker,GridUnitType.Star)});
            var line=WeekMarker();line.HorizontalAlignment=HorizontalAlignment.Right;
            if(week.Marker==0){Grid.SetColumn(line,1);line.HorizontalAlignment=HorizontalAlignment.Left;}
            else line.Margin=new Thickness(0,0,week.Marker==100?0:-1,0);
            guide.Children.Add(line);grid.Children.Add(guide);
        }
        return grid;
    }
    static string Burn(double value){return value<0?"-":value.ToString("0.#")+"%";}
    static string Outcome(Week w){
        if(w==null)return "-";
        if(w.Used>=100)return "已耗尽";
        if(w.Stale)return "等待更新";
        if(w.Rate<0)return "-";
        return w.Exhaust==0?"可用至重置":Local(w.Exhaust*1000,"M 月 d 日  HH:mm");
    }
    static FrameworkElement Pace(Week w){
        return Pair(Txt("本周已用 "+Burn(w.Used),12,Sub),Txt("本周时间剩余 "+Pct(w.Marker),12,Sub));
    }
    static FrameworkElement Trace(Log log){
        const int w=288,h=68;
        var p=new Canvas{Width=w,Height=h};
        var a=log.Samples.Where(z=>z.Speed>0).Reverse().Take(28).Reverse().Select(z=>z.Speed).ToArray();
        foreach(int y in new[]{6,34,62})p.Children.Add(new Line{X1=0,X2=w,Y1=y,Y2=y,Stroke=C("#393A3F"),StrokeThickness=.8,StrokeDashArray=new DoubleCollection{2,4}});
        if(a.Length<2)return p;
        double lo=a.Min(),hi=a.Max(),range=Math.Max(.01,hi-lo);
        var path=new PathFigure();Point prev=new Point();
        for(int i=0;i<a.Length;i++){
            Point pt=new Point(2.0+(w-8.0)*i/(a.Length-1),hi==lo?34:62-(a[i]-lo)*56/range);
            if(i==0)path.StartPoint=pt;
            else{
                double dx=(pt.X-prev.X)*.35;
                path.Segments.Add(new BezierSegment(new Point(prev.X+dx,prev.Y),new Point(pt.X-dx,pt.Y),pt,true));
            }
            prev=pt;
        }
        var shade=path.Clone();shade.Segments.Add(new LineSegment(new Point(prev.X,h),true));shade.Segments.Add(new LineSegment(new Point(2,h),true));shade.IsClosed=true;
        p.Children.Add(new Path{Data=new PathGeometry(new[]{shade}),Fill=C("#155598FF")});
        p.Children.Add(new Path{Data=new PathGeometry(new[]{path}),Stroke=C(Blue),StrokeThickness=1.8,StrokeLineJoin=PenLineJoin.Round});
        var mark=Dot(Blue,8);mark.Stroke=C(Card);mark.StrokeThickness=1.5;Canvas.SetLeft(mark,prev.X-4);Canvas.SetTop(mark,prev.Y-4);p.Children.Add(mark);
        return p;
    }
    FrameworkElement SpeedPeek(Log l){
        var last=l.Samples.LastOrDefault();var speeds=l.Samples.Where(x=>x.Speed>0).Select(x=>x.Speed).ToArray();
        var times=l.Ttft.OrderBy(v=>v).ToArray();int mid=times.Length/2;
        double median=times.Length==0?0:(times[mid]+times[(times.Length-1)/2])/2.0;
        var header=HeadingLine("生成速度",last!=null&&last.Wait?"估算，含等待":"估算");
        return Col(header,Margin(Pair(Readout(Rate(last==null?0:last.Speed),"tok/s"),Margin(Txt(speeds.Length>0?"最近 "+Math.Min(speeds.Length,28)+" 次请求":"等待请求",12,Dim),0,12)),0,8),
            Margin(Trace(l),0,8,0,12),
            Cells(Third("会话均速",Rate(l.GenSeconds>0?l.GenOutput/l.GenSeconds:0)),Third("端到端",Rate(l.Elapsed>0?l.FinishedOutput*1000.0/l.Elapsed:0)),Third("峰值速度",Rate(speeds.DefaultIfEmpty().Max()))),
            Div(12),Pair(Txt("首字延迟",13,Sub),Txt(times.Length==0?"等待首轮完成":"P50  "+TimeMs(median)+"   /   最近  "+TimeMs(l.Ttft.Last()),12,Text)));
    }
    FrameworkElement UsagePeek(Log l){
        var t=l.Sum;
        return Col(HeadingLine("用量与缓存",V.Scope),
            Margin(Pair(Readout(Format(t.Total),"tokens"),Margin(Col(Txt("缓存命中率",12,Dim),Txt(Pct(t.Hit),16,Blue,true)),0,4)),0,8),
            Margin(Mix(new[]{t.Cached,t.Uncached,t.Output},new[]{Ink,"#A2A6B2","#E3E5EA"},8),0,12,0,8),
            LeftRight("缓存读取",N(t.Cached),Ink),LeftRight("未缓存输入",N(t.Uncached),"#A2A6B2"),LeftRight("输出",N(t.Output),"#E3E5EA"),Div(12),
            Cells(Third("今日用量",Format(V.Today.Total)),Third("本月用量",Format(V.Month.Total)),Third("会话请求",N(l.Samples.Count)+" 次")));
    }
    FrameworkElement LimitPeek(){
        var q=MainLimit();bool ok=q!=null&&Fresh(q);var lim=V.Quota;
        string time=ok&&q.Reset>0?Local(q.Reset*1000,"M 月 d 日  HH:mm"):"—";
        var c=Col(HeadingLine("账号共享额度",lim!=null?PlanName(lim.Plan):"Codex"),
            Margin(Pair(Readout(ok?Pct(q.Remaining):q==null?"-":"—",q==null?"":LimitName(q.Minutes)),Margin(Txt(ok&&q.Reset>0?Left(q.Reset-Now/1000)+" 后重置":"",12,Sub),0,12)),0,8),
            Margin(q!=null&&q.Minutes==10080?WeekBar(ok?q.Remaining:0,V.Forecast,11):Bar(ok?q.Remaining:0,Ink,8),0,10,0,6));
        var w=V.Forecast;
        if(w!=null){
            c.Children.Add(Pace(w));c.Children.Add(Div(11));
            c.Children.Add(Cells(Third("今日消耗",Burn(w.Today)),Third("日均速度",Burn(w.Rate)),Third("每日预算","14.3%")));
            c.Children.Add(Margin(DataLine("预计耗尽",Outcome(w),w.Exhaust>0?Amber:Text),0,8));
        }
        c.Children.Add(DataLine("下次重置",time));c.Children.Add(Div(8));
        foreach(int m in new[]{300,10080}){
            if(q!=null&&q.Minutes==m)continue;
            var x=lim==null?null:lim.Values.FirstOrDefault(z=>z.Minutes==m);
            c.Children.Add(DataLine(LimitName(m),x==null?"-":Fresh(x)?Pct(x.Remaining):"等待更新",x==null?Dim:Text));
            if(x!=null&&Fresh(x)){c.Children.Add(Bar(x.Remaining,Ink,4));if(x.Reset>0)c.Children.Add(DataLine("重置时间",Local(x.Reset*1000,"M 月 d 日  HH:mm")));}
        }
        return c;
    }
    FrameworkElement ContextPeek(Log l){
        double pct=l.Window<=0||l.Context<=0?-1:100.0*l.Context/l.Window;
        return Col(HeadingLine("上下文窗口",Model(l.Model)),Margin(Pair(Readout(Pct(pct),"已用"),Margin(Txt((l.Context>0?Format(l.Context):"—")+" / "+(l.Window>0?Format(l.Window):"—")+" tokens",12,Sub),0,12)),0,8),
            Margin(Bar(pct,pct>85?Amber:Ink,8),0,12,0,8),
            DataLine("剩余空间",pct<0?"—":Exact(Math.Max(0,l.Window-l.Context))),
            DataLine("上下文已压缩",N(l.Compressions)+" 次"),Div(8),
            Pair(Txt("会话步骤",14,Text,true),Txt(l.Turns+" 轮   ·   "+l.Steps+" 步",12,Sub)),
            Margin(Mix(new long[]{l.Tools,l.Thinking,l.Replies,l.Users},new[]{Ink,"#707783","#A8B0BC","#E3E5EA"},6),0,12,0,8),
            LeftRight("工具与命令",N(l.Tools),Ink),LeftRight("推理步骤",N(l.Thinking),"#707783"),LeftRight("模型回复",N(l.Replies),"#A8B0BC"),LeftRight("用户输入",N(l.Users),"#E3E5EA"));
    }
    Button Expand(string title,int page){
        var b=ActionBox(Row(Txt("展开"+title,12,Blue,true),Margin(Icon("arrow",14,Blue),3)),
            ()=>Details(page),"展开"+title,"#233045",9,7,"#304460");
        b.Focusable=false;b.ToolTip=null;
        return b;
    }
    public Border Flyout(int id){
        Log l=V==null?null:V.Current;
        FrameworkElement body;
        if(l==null)body=Col(Txt(ChipTitles[id-1],15,Text,true),Margin(Note(V!=null&&V.Desktop?"正在匹配当前对话的本机记录。":"正在等待本机会话数据。"),0,12));
        else if(id==1)body=SpeedPeek(l);else if(id==2)body=UsagePeek(l);else if(id==3)body=LimitPeek();else body=ContextPeek(l);
        int page=new[]{0,5,2,6,3}[id];
        string title=new[]{"","请求记录","用量明细","额度记录","上下文"}[id];
        string meta=id==3&&V!=null&&V.Quota!=null?"上报于 "+Local(V.Quota.At,"HH:mm"):(V==null?"正在读取":V.Scope);
        if(id==1&&l!=null)meta=Model(l.Model);
        if(id==2&&l!=null)meta="仅此对话";
        if(l==null){title="会话列表";page=1;}
        var route=id==4&&V!=null?RoutingLink(true):null;
        var actions=Row(route==null?null:Margin(Expand("路由",7),0,0,6),Expand(title,page));
        var panel=Box(Col(body,route,Margin(Pair(Txt(meta,12,Dim),actions),0,12)),Card,16,18,16,"#3B3C40");
        panel.Width=FlyWidth;panel.Language=Lang;TextOptions.SetTextRenderingMode(panel,TextRenderingMode.Grayscale);
        return panel;
    }
}
}
