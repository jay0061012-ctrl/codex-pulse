using System;
using System.Collections.Generic;
using System.Linq;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Shapes;

namespace Pulse {
internal partial class Dashboard {
    bool trendOpen,previousWeek;

    FrameworkElement TrendSection(){
        var body=new Border();
        Button toggle=null;
        Action refresh=delegate{
            string verb=trendOpen?"收起":"展开";
            toggle.Content=Pair(Row(Margin(Icon("trend",16,Blue),0,0,7),Txt("7 天消耗趋势",13,Text,true)),
                Row(Txt(verb,12,Blue),Margin(Icon(trendOpen?"up":"down",16,Blue),3)));
            AutomationProperties.SetName(toggle,verb+"7 天消耗趋势");
            body.Child=trendOpen?TrendBody():null;
        };
        toggle=ActionBox(null,delegate{
            trendOpen=!trendOpen;
            previousWeek=false;
            refresh();
        },"7 天消耗趋势","#272B33",10,7,"#303846");
        toggle.ToolTip=null;
        refresh();
        return Col(toggle,body);
    }

    FrameworkElement TrendBody(){
        var host=new StackPanel{Margin=new Thickness(0,10,0,0)};
        var range=Txt("",12,Dim);
        var plot=new Border{Margin=new Thickness(0,6,0,0)};
        var tabs=Row();
        var buttons=new Button[2];
        var today=V.Date==default(DateTime)?DateTime.Today:V.Date.Date;
        var data=V.QuotaTrend==null?new Dictionary<DateTime,List<double>>():V.QuotaTrend.Value;
        Action update=delegate{
            var start=Week.FirstDay(today,previousWeek);
            range.Text=start.ToString("M/d")+" – "+start.AddDays(6).ToString("M/d");
            for(int j=0;j<2;j++){
                bool selected=previousWeek==(j==1);
                buttons[j].Background=C(selected?"#273C5B":"#00000000");
                ((TextBlock)buttons[j].Content).Foreground=C(selected?Blue:Sub);
                AutomationProperties.SetItemStatus(buttons[j],selected?"已选择":"");
            }
            plot.Child=DrawTrend(data,start,today);
        };
        for(int i=0;i<2;i++){
            bool last=i==1;
            string name=last?"上周":"近 7 天";
            var b=ActionBox(Txt(name,12),()=>{previousWeek=last;update();},
                last?"上周一至周日":"含今天的近 7 天","#00000000",10,4);
            // ActionBox normally restores a fixed background when the pointer leaves.
            b.MouseLeave+=(s,e)=>b.Background=C(previousWeek==last?"#273C5B":"#00000000");
            b.LostKeyboardFocus+=(s,e)=>b.Background=C(previousWeek==last?"#273C5B":"#00000000");
            buttons[i]=b;tabs.Children.Add(b);
        }
        var selector=Box(tabs,Base,9,2,2);
        selector.HorizontalAlignment=HorizontalAlignment.Left;
        host.Children.Add(Pair(selector,range));
        host.Children.Add(plot);
        update();
        return host;
    }

    static double AxisStep(double maximum){
        foreach(double step in new double[]{1,2,2.5,5,10,15,20,25,30,40,50})
            if(maximum<=4*step)return step;
        return Math.Ceiling(maximum/100)*25;
    }
    static void AtPoint(Canvas plot,FrameworkElement element,double x,double y){
        Canvas.SetLeft(element,x);Canvas.SetTop(element,y);plot.Children.Add(element);
    }
    static TextBlock Caption(string value,string color,double width,bool bold=false){
        var t=Txt(value,12,color,bold);
        t.Width=width;t.TextAlignment=TextAlignment.Center;
        return t;
    }
    static FrameworkElement DrawTrend(Dictionary<DateTime,List<double>> data,DateTime start,DateTime today){
        var dates=Enumerable.Range(0,7).Select(i=>start.AddDays(i)).ToArray();
        var values=dates.Select(d=>data.ContainsKey(d)?data[d].Sum():-1).ToArray();
        int count=values.Count(v=>v>=0);
        if(count==0)return Margin(Txt("这 7 天暂无额度记录",13,Dim),0,15,0,10);
        // The quota card has 298 logical pixels of usable width at all DPI settings.
        const double left=45,spacing=38.5,top=14,bottom=112;
        double step=AxisStep(values.Max()),max=4*step;
        var plot=new Canvas{Width=296,Height=158};
        AutomationProperties.SetName(plot,"每日消耗占周额度的百分比");
        for(int i=0;i<=4;i++){
            double y=bottom-i*(bottom-top)/4;
            var label=Caption(Pct(step*i),Dim,35);
            label.TextAlignment=TextAlignment.Right;
            AtPoint(plot,label,-2,y-8.5);
            plot.Children.Add(new Line{X1=40,X2=282,Y1=y,Y2=y,Stroke=C(i==0?"#414349":"#313338"),StrokeThickness=.7});
        }
        var points=values.Select((v,i)=>new Point(left+i*spacing,bottom-(bottom-top)*Math.Max(0,v)/max)).ToArray();
        // Draw separate runs. A gap in the data must never look like a
        // known zero or a measured slope between two distant observations.
        for(int i=0;i<7;){
            if(values[i]<0){i++;continue;}
            int first=i++;
            while(i<7&&values[i]>=0)i++;
            if(i-first<2)continue;
            var line=new Polyline{Stroke=C(Ink),StrokeThickness=2,StrokeLineJoin=PenLineJoin.Round};
            var fill=new Polygon{Fill=new LinearGradientBrush(Color.FromArgb(60,85,152,255),Color.FromArgb(4,85,152,255),90)};
            fill.Points.Add(new Point(points[first].X,bottom));
            for(int j=first;j<i;j++){fill.Points.Add(points[j]);line.Points.Add(points[j]);}
            fill.Points.Add(new Point(points[i-1].X,bottom));
            plot.Children.Add(fill);plot.Children.Add(line);
        }
        for(int i=0;i<7;i++){
            var date=dates[i];var p=points[i];
            bool current=date==today,known=values[i]>=0;
            string detail=date.ToString("yyyy 年 M 月 d 日")+"  ·  "+(known?Burn(values[i]):"暂无记录");
            if(known){
                if(data[date].Count>1)detail+="\n分段消耗  "+string.Join(" + ",data[date].Select(Burn));
                if(current)AtPoint(plot,Dot("#405598FF",15),p.X-7.5,p.Y-7.5);
                var dot=Dot(current?Blue:Ink,7);dot.Stroke=C(Card);dot.StrokeThickness=1.5;
                AtPoint(plot,dot,p.X-3.5,p.Y-3.5);
            }
            // Keep exact values in the date columns, away from steep line segments.
            AtPoint(plot,Caption(current?"今天":date.ToString("d日"),current?Blue:Dim,38,current),p.X-19,bottom+8);
            AtPoint(plot,Caption(known?Burn(values[i]):"—",!known?Dim:current?Blue:Text,38,known),p.X-19,bottom+26);
            var hit=Tip(Box(null,"#00000000",6),detail);
            hit.Width=spacing;hit.Height=plot.Height;
            AutomationProperties.SetName(hit,detail);
            hit.MouseEnter+=(s,e)=>hit.Background=C("#105598FF");
            hit.MouseLeave+=(s,e)=>hit.Background=Brushes.Transparent;
            AtPoint(plot,hit,p.X-spacing/2,0);
        }
        var chart=Col(plot);
        bool split=dates.Any(d=>data.ContainsKey(d)&&data[d].Count>1);
        if(count<7||split)chart.Children.Add(Margin(Pair(
            Txt(count<7?"— 暂无记录":"",12,Dim),
            Txt(split?"重置日分段合计":"已记录 "+count+" / 7 天",12,Dim)),0,7));
        return chart;
    }
}
}
