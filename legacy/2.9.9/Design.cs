using System;
using System.Globalization;
using System.Collections.Generic;
using System.Linq;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Shapes;
using System.Windows.Markup;
using System.Windows.Input;
using System.Windows.Media.Effects;
using System.Windows.Automation;
using System.Windows.Controls.Primitives;

namespace Pulse {
internal partial class Dashboard {
    const string Text="#F3F3F5", Sub="#C0C1C6", Dim="#9B9CA4", Blue="#80B1FF", Green="#8CCBA9", Amber="#E9B572",
        Edge="#343438", Track="#393A40", Card="#1C1D20", Base="#161719", Muted="#27282D", Ink="#5598FF";
    static Dictionary<string,SolidColorBrush> palette=new Dictionary<string,SolidColorBrush>();
    static SolidColorBrush C(string c){
        SolidColorBrush b;
        if(!palette.TryGetValue(c,out b)){b=new SolidColorBrush((Color)ColorConverter.ConvertFromString(c));b.Freeze();palette[c]=b;}return b;
    }
    static FontFamily font=new FontFamily("Segoe UI, Microsoft YaHei UI");
    static readonly System.Windows.Markup.XmlLanguage Lang=System.Windows.Markup.XmlLanguage.GetLanguage("zh-Hans");
    static T Margin<T>(T x,double left=0,double top=0,double right=0,double bottom=0) where T:FrameworkElement {
        x.Margin=new Thickness(left,top,right,bottom);return x;
    }
    static TextBlock Txt(string s,double size=13,string color=Text,bool strong=false){
        var b=new TextBlock{Language=Lang,Text=s,FontFamily=font,FontSize=size<12?12:Math.Round(size),FontWeight=strong?FontWeights.SemiBold:FontWeights.Normal,
            Foreground=C(color),VerticalAlignment=VerticalAlignment.Center,TextTrimming=TextTrimming.CharacterEllipsis, TextWrapping=TextWrapping.NoWrap};
        System.Windows.Documents.Typography.SetNumeralAlignment(b,FontNumeralAlignment.Tabular);
        return b;
    }
    static TextBlock Note(string s,double size=12,string color=Dim){
        var b=Txt(s,size,color);b.TextWrapping=TextWrapping.Wrap;b.LineHeight=size+7;return b;
    }
    static StackPanel Col(params UIElement[] controls){var p=new StackPanel();foreach(var a in controls)if(a!=null)p.Children.Add(a);return p;}
    static StackPanel Row(params UIElement[] controls){var s=Col(controls);s.Orientation=Orientation.Horizontal;s.VerticalAlignment=VerticalAlignment.Center;return s;}
    static Border Box(UIElement child,string bg,double radius=8,double px=0,double py=0,string stroke=null){
        return new Border{Child=child,Background=C(bg),CornerRadius=new CornerRadius(radius),Padding=new Thickness(px,py,px,py),BorderBrush=stroke==null?null:C(stroke),BorderThickness=new Thickness(stroke==null?0:1)};
    }
    static Grid Pair(UIElement a,UIElement b) {
        Grid g=new Grid();g.ColumnDefinitions.Add(new ColumnDefinition());g.ColumnDefinitions.Add(new ColumnDefinition{Width=GridLength.Auto});
        g.Children.Add(a);Grid.SetColumn(b,1);g.Children.Add(b);return g;
    }
    static Grid Cells(params UIElement[] elems) {
        Grid g=new Grid();foreach(var e in elems){Grid.SetColumn(e,g.ColumnDefinitions.Count);g.ColumnDefinitions.Add(new ColumnDefinition());g.Children.Add(e);}return g;
    }
    static T Tip<T>(T e,string s) where T:FrameworkElement {e.ToolTip=s;ToolTipService.SetInitialShowDelay(e,320);ToolTipService.SetShowDuration(e,20000);return e;}
    // Keep the original appearance, but use ButtonBase's press, capture,
    // cancellation and keyboard handling. A stray mouse-up cannot invoke it.
    static readonly Lazy<ControlTemplate> ButtonSkin=new Lazy<ControlTemplate>(()=>(ControlTemplate)XamlReader.Parse(@"
<ControlTemplate xmlns='http://schemas.microsoft.com/winfx/2006/xaml/presentation' TargetType='Button'>
<Border CornerRadius='8' Background='{TemplateBinding Background}' Padding='{TemplateBinding Padding}'>
<ContentPresenter VerticalAlignment='Center' HorizontalAlignment='Stretch'/>
</Border></ControlTemplate>"));
    static Button ActionBox(UIElement child,Action go,string tip,string bg="#00000000",double x=4,double y=4,string hover="#303136"){
        var b=new Button{Content=child,Template=ButtonSkin.Value,Background=C(bg),ClickMode=ClickMode.Release,
            Padding=new Thickness(x,y,x,y),Cursor=Cursors.Hand,FocusVisualStyle=null};
        Tip(b,tip);AutomationProperties.SetName(b,tip);
        b.MouseEnter+=(s,e)=>b.Background=C(hover);b.MouseLeave+=(s,e)=>b.Background=C(bg);
        b.GotKeyboardFocus+=(s,e)=>b.Background=C("#374863");b.LostKeyboardFocus+=(s,e)=>b.Background=C(bg);
        b.Click+=(s,e)=>{e.Handled=true;go();};
        return b;
    }
    static Dictionary<string,string> paths=new Dictionary<string,string>{
        {"route","M6,1 A3,3 0 1 0 6.01,1 M18,1 A3,3 0 1 0 18.01,1 M6,17 A3,3 0 1 0 6.01,17 M6,7 L6,17 M18,7 L18,9 Q18,12 15,12 L9,12 Q6,12 6,15"},
        {"warning","M12,2 A10,10 0 1 0 12.01,2 M12,7 L12,13 M12,16 L12,16.4"},
        {"pulse","M1,12 L6,12 9,4 14,20 17,12 23,12"},
        {"trend","M2,17 L9,10 14,14 22,5 M15,5 L22,5 22,12"},
        {"up","M6,15 L12,9 18,15"},
        {"arrow","M6,18 L18,6 M6,6 L18,6 18,18"},
        {"token","M4,6 C4,1 20,1 20,6 C20,11 4,11 4,6 M4,6 L4,18 C4,23 20,23 20,18 L20,6 M4,12 C4,17 20,17 20,12"},
        {"pie","M10,3 A9,9 0 1 0 21,14 L10,14 Z M14,2 A9,9 0 0 1 23,11 L14,11 Z"},
        {"quota","M3,16 A9.5,9.5 0 1 1 21,16 M12,14 L17,8 M10,15 A2,2 0 1 0 14,15 A2,2 0 1 0 10,15 M6,20 L18,20"},
        {"clock","M12,2 A10,10 0 1 0 12.01,2 M12,6 L12,12 16,14"},
        {"cal","M4,5 L20,5 Q22,5 22,7 L22,19 Q22,21 20,21 L4,21 Q2,21 2,19 L2,7 Q2,5 4,5 M7,2 L7,8 M17,2 L17,8 M3,11 L21,11"},
        {"down","M6,9 L12,15 18,9"},{"right","M9,6 L15,12 9,18"},{"back","M20,12 L4,12 M11,5 L4,12 11,19"},
        {"close","M5,5 L19,19 M5,19 L19,5"},{"min","M5,12 L19,12"},
        {"pin","M8,4 L20,4 20,6 18,8 18,13 21,16 7,16 10,13 10,8 8,6 Z M14,16 L14,22"},
        {"more","M4,6 L20,6 M4,12 L20,12 M4,18 L20,18"},
        {"check","M4,12 L10,18 20,6"},{"chat","M4,3 L20,3 Q22,3 22,5 L22,16 Q22,18 20,18 L10,18 4,22 4,18 Q2,18 2,16 L2,5 Q2,3 4,3"},
        {"info","M12,2 A10,10 0 1 0 12.01,2 M12,11 L12,17 M12,7 L12,7.25"},
        {"chart","M4,20 L4,12 M10,20 L10,4 M16,20 L16,8 M22,20 L22,16"},
        {"refresh","M20,10 A8.5,8.5 0 1 0 19,17 M20,4 L20,10 14,10"},
        {"target","M12,3 A9,9 0 1 0 12.01,3 M12,9 A3,3 0 1 0 12.01,9 M12,1 L12,5 M12,19 L12,23 M1,12 L5,12 M19,12 L23,12"},
        {"grip","M9,5 L9,5.2 M15,5 L15,5.2 M9,12 L9,12.2 M15,12 L15,12.2 M9,19 L9,19.2 M15,19 L15,19.2"}
    };
    static FrameworkElement Icon(string name,double size=17,string color=Sub){
        var p=new Path{Stroke=C(color),StrokeThickness=name=="grip"?3:2,StrokeLineJoin=PenLineJoin.Round,StrokeStartLineCap=PenLineCap.Round,StrokeEndLineCap=PenLineCap.Round,Data=Geometry.Parse(paths[name])};
        var grid=new Grid{Width=24,Height=24};grid.Children.Add(p);
        return new Viewbox{Child=grid,Width=size,Height=size,VerticalAlignment=VerticalAlignment.Center};
    }
    static Ellipse Dot(string color,double size=7){return new Ellipse{Fill=C(color),Width=size,Height=size,VerticalAlignment=VerticalAlignment.Center};}
    static Border Div(double y=10){return Margin(new Border{Height=1,Background=C(Edge)},0,y,0,y);}
    static Border Bar(double percentage,string color=Blue,double h=6) {
        double p=Math.Max(0,Math.Min(100,percentage));
        var g=new Grid{Height=h};g.ColumnDefinitions.Add(new ColumnDefinition{Width=new GridLength(p,GridUnitType.Star)});
        g.ColumnDefinitions.Add(new ColumnDefinition{Width=new GridLength(100-p,GridUnitType.Star)});
        if(p>0)g.Children.Add(Box(null,color,h/2));
        return Box(g,Track,h/2);
    }
    static Border Mix(long[] v,string[] colors,double h=7){
        if(v.Sum()==0)return Bar(0,Blue,h);
        var g=new Grid{Height=h};for(int i=0;i<v.Length;i++){
            g.ColumnDefinitions.Add(new ColumnDefinition{Width=new GridLength(v[i],GridUnitType.Star)});
            if(v[i]<=0)continue;
            var b=Box(null,colors[i],0);Grid.SetColumn(b,i);g.Children.Add(b);
        }
        g.SizeChanged+=(s,e)=>g.Clip=new RectangleGeometry(new Rect(0,0,g.ActualWidth,h),h/2,h/2);
        return Box(g,Track,h/2);
    }
    static Border Tile(params UIElement[] contents){return Margin(Box(Col(contents),Card,12,16,12),0,0,0,8);}
    static FrameworkElement Heading(string icon,string name,UIElement rhs){
        return Pair(Row(Icon(icon,16,Sub),Margin(Txt(name,14,Text,true),8)),rhs);
    }
    static Border Tag(string s,string color,string bg){return Box(Txt(s,11.5,color,true),bg,7,8,3);}
    static string Format(double n){if(n<0)return "—";if(n>=1e9)return(n/1e9).ToString("0.##")+"B";if(n>=1e6)return(n/1e6).ToString("0.##")+"M";if(n>=1e3)return(n/1e3).ToString("0.#")+"K";return n.ToString("0");}
    static string Pct(double p){return p<0?"—":p.ToString("0.#")+"%";}
    static string Rate(double n){return n<=0?"—":n.ToString("0.#");}
    static string TimeMs(double n){return n<=0?"—":n<1000?n.ToString("0")+" ms":(n/1000).ToString("0.0")+" s";}
    static string N(long n){return n.ToString("N0",CultureInfo.InvariantCulture);}
    static string Local(long ms,string fmt){return DateTimeOffset.FromUnixTimeMilliseconds(ms).LocalDateTime.ToString(fmt);}
    static long Now {get{return DateTimeOffset.Now.ToUnixTimeMilliseconds();}}
    static string Left(long seconds){
        if(seconds<=0)return "待更新";
        TimeSpan x=TimeSpan.FromSeconds(seconds);return (x.Days>0?x.Days+" 天 ":"")+(x.Hours>0||x.Days>0?x.Hours+" 时 ":"")+(x.TotalMinutes<1?"<1 分":x.Minutes+" 分");
    }
    static string Model(string m){return m.Replace("gpt-","GPT-").Replace("-astra"," Astra").Replace("-sol"," Sol").Replace("-luna"," Luna");}
    static FrameworkElement Stat(string name,string val,string unit=null,string dot=null,double size=15){
        FrameworkElement label=dot==null?(FrameworkElement)Txt(name,11.8,Sub):Row(Margin(Dot(dot,6),0,0,5),Txt(name,11.8,Sub));
        return Col(label,Margin(Row(Txt(val,size,Text,true),unit==null?null:Margin(Txt(unit,11.2,Dim),4,2)),0,2));
    }
    static FrameworkElement Spark(Log l){
        const double w=124,h=40;
        Canvas canvas=new Canvas{Width=w,Height=h};var ss=l.Samples.Where(x=>x.Speed>0).ToList();
        var a=ss.Skip(Math.Max(0,ss.Count-24)).Select(s=>s.Speed).ToArray();
        if(a.Length<2){canvas.Children.Add(new Line{X1=0,X2=w,Y1=h-6,Y2=h-6,Stroke=C(Track)});return canvas;}
        double min=a.Min(),max=a.Max();
        var line=new Polyline{Stroke=C(Blue),StrokeThickness=1.7,StrokeLineJoin=PenLineJoin.Round};
        var fill=new Polygon{Fill=new LinearGradientBrush(Color.FromArgb(82,74,139,254),Color.FromArgb(0,74,139,254),90)};
        fill.Points.Add(new Point(0,h));
        for(int i=0;i<a.Length;i++){
            Point p=new Point((w-4)*i/(a.Length-1),max==min?20:h-6-29*(a[i]-min)/(max-min));line.Points.Add(p);fill.Points.Add(p);
        }
        fill.Points.Add(new Point(w-4,h));canvas.Children.Add(fill);canvas.Children.Add(line);var dot=Dot(Blue,5);
        Canvas.SetLeft(dot,w-6.5);Canvas.SetTop(dot,line.Points.Last().Y-2.5);canvas.Children.Add(dot);
        return Tip(canvas,"最近 "+a.Length+" 个可估算的请求 · "+Rate(min)+" – "+Rate(max)+" tok/s");
    }

    static readonly Lazy<ControlTemplate> ScrollSkin=new Lazy<ControlTemplate>(()=>(ControlTemplate)XamlReader.Parse(@"
<ControlTemplate xmlns='http://schemas.microsoft.com/winfx/2006/xaml/presentation' xmlns:x='http://schemas.microsoft.com/winfx/2006/xaml' TargetType='{x:Type ScrollViewer}'>
<Grid><ScrollContentPresenter x:Name='PART_ScrollContentPresenter' Margin='0,0,6,0' Content='{TemplateBinding Content}' CanContentScroll='False'/>
<ScrollBar Name='PART_VerticalScrollBar' MinWidth='0' MaxWidth='4' HorizontalAlignment='Right' Orientation='Vertical' Width='4' Value='{TemplateBinding VerticalOffset}' Maximum='{TemplateBinding ScrollableHeight}' ViewportSize='{TemplateBinding ViewportHeight}' Visibility='{TemplateBinding ComputedVerticalScrollBarVisibility}'>
<ScrollBar.Template><ControlTemplate TargetType='{x:Type ScrollBar}'><Track x:Name='PART_Track' IsDirectionReversed='True'>
<Track.DecreaseRepeatButton><RepeatButton Command='ScrollBar.PageUpCommand' Opacity='0'/></Track.DecreaseRepeatButton>
<Track.Thumb><Thumb><Thumb.Template><ControlTemplate TargetType='{x:Type Thumb}'><Border Background='#434650' CornerRadius='3'/></ControlTemplate></Thumb.Template></Thumb></Track.Thumb>
<Track.IncreaseRepeatButton><RepeatButton Command='ScrollBar.PageDownCommand' Opacity='0'/></Track.IncreaseRepeatButton>
</Track></ControlTemplate></ScrollBar.Template></ScrollBar></Grid></ControlTemplate>"));
}
}

