#if PREVIEW
using System;
using System.IO;
using System.Linq;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Input;
using System.Windows.Automation;
namespace Pulse {
internal partial class Dashboard {
    // Preview the real strip alongside a representative text selector.
    public FrameworkElement SelectorPreview(){
        Fit(480);
        var name=Txt(Model(V.Current.Model),13.5,"#F6F6F6");
        name.VerticalAlignment=VerticalAlignment.Center;
        var row=Row(Mini,Margin(name,8),Margin(Icon("down",14,Sub),6));
        row.VerticalAlignment=VerticalAlignment.Center;
        row.HorizontalAlignment=HorizontalAlignment.Center;
        return new Border{Child=row,Height=46,CornerRadius=new CornerRadius(16),Background=C("#343435"),Padding=new Thickness(12,0,12,0)};
    }
}
class Preview {
    static Button FindLink(DependencyObject root,string name){
        Button b=root as Button;
        if(b!=null&&AutomationProperties.GetName(b).Contains(name))return b;
        for(int i=0;i<VisualTreeHelper.GetChildrenCount(root);i++){
            Button hit=FindLink(VisualTreeHelper.GetChild(root,i),name);
            if(hit!=null)return hit;
        }
        return null;
    }
    static void Press(Dashboard ui,string name){
        ui.Full.Measure(new Size(356,790));ui.Full.Arrange(new Rect(0,0,356,790));ui.Full.UpdateLayout();
        Button b=FindLink(ui.Full,name);
        Checks.Check(b!=null,"link "+name);
        b.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
    }
    static void Navigate(Dashboard ui){
        string[] labels={"","点击切换会话","查看本月每日用量","查看上下文与工具分布","面板设置","查看测速口径","查看额度记录","查看模型路由与子代理"};
        for(int i=1;i<labels.Length;i++){
            Press(ui,labels[i]);Checks.Check(ui.Page==i,"open details");
            Press(ui,"返回仪表盘");Checks.Check(ui.Page==0,"back");
        }
        bool pin=false,mini=false,follow=false,change=false;
        ui.TogglePin=()=>pin=true;ui.Collapse=()=>mini=true;ui.SelectInline=()=>follow=true;ui.Select=id=>change=true;
        Press(ui,"点击切换会话");Press(ui,"跟随当前窗口");Press(ui,"面板设置");Press(ui,"对齐模型");Press(ui,"返回仪表盘");
        Press(ui,"展开后保持");Press(ui,"收起为状态条");
        Checks.Check(pin&&mini&&follow&&change,"control callbacks");
        Console.WriteLine("PASS | navigation, pin, collapse, session and dock callbacks");
    }
    static void Png(FrameworkElement e,double w,double h,string name,int scale=2) {
        e.Measure(new Size(w,h));var ds=e.DesiredSize; Size size=new Size(double.IsInfinity(w)?Math.Ceiling(ds.Width):w,double.IsInfinity(h)?Math.Ceiling(ds.Height):h);
        e.Arrange(new Rect(new Point(0,0),size));e.UpdateLayout();
        var bmp=new RenderTargetBitmap((int)(size.Width*scale),(int)(size.Height*scale),scale*96,scale*96,PixelFormats.Pbgra32);
        bmp.Render(e);var enc=new PngBitmapEncoder();enc.Frames.Add(BitmapFrame.Create(bmp));
        using(var file=File.Create(name+".png"))enc.Save(file);Console.WriteLine("{0} {1}",name,size);
    }
    static void ModePreview(){
        string model="gpt-6.3-astra";
        var choice=new ModelChoice(model,"persistent");
        var wire=ModelChoice.FromRequest(model,"disabled");
        var turn=new TurnRoute{Context=choice,Applied=choice,Update=wire};
        turn.Response(model,1);turn.Response(model,2);
        var current=new Log{Model=model,Route=turn,Window=258400,Context=86300,Turns=1,Users=1,Replies=2,Thinking=3,Commands=4};
        var v=new View{Current=current,Picker=choice,Before=choice};
        foreach(string selection in new[]{"persistent","ultra","max"}){
            var chosen=new ModelChoice(model,selection);
            var request=selection=="persistent"?wire:ModelChoice.FromRequest(model,selection=="ultra"?"xhigh":"max");
            var child=new TurnRoute{Context=chosen,Applied=chosen,Update=request};
            child.Response(model,3);
            v.Agents.Add(new AgentRoute{Id=selection,Path="/root/"+(selection=="persistent"?"review":selection=="ultra"?"build":"test"),
                Current=true,Running=true,State="运行中",Dispatch=request,Check=new RouteCheck(child,request)});
        }
        var ui=new Dashboard();ui.Render(v);ui.Go(7);
        Checks.Check(!v.Alert,"mode example should be consistent");
        Png(ui.Full,356,double.PositiveInfinity,"mode-example",2);
        Png(ui.Flyout(4),328,double.PositiveInfinity,"mode-hover",2);
    }
    static void RoutePreview(){
        ModePreview();
        var stamp=RoutingChecks.FingerprintExample();
        var simulation=new Dashboard();simulation.Render(stamp);simulation.Go(7);
        Png(simulation.Full,356,725,"fingerprint-example",2);
        Png(Dashboard.NoticeCard(stamp),328,double.PositiveInfinity,"fingerprint-notice",2);
        Png(simulation.SelectorPreview(),double.PositiveInfinity,46,"fingerprint-strip",3);
        var example=RoutingChecks.PreferenceExample();
        example.Desktop=true;
        var log=example.Current;
        log.Window=258400;log.Context=86300;log.Turns=1;log.Users=1;log.Commands=5;log.Replies=2;log.Thinking=3;
        var panel=new Dashboard();panel.Render(example);panel.Go(7);
        Png(panel.Full,356,790,"guard-vs-route",2);
        Png(Dashboard.NoticeCard(example),328,double.PositiveInfinity,"guard-notice",2);
        Png(panel.SelectorPreview(),double.PositiveInfinity,46,"guard-strip",3);
        ModelChoice updated=ModelChoice.Empty;panel.SetGuard=choice=>updated=choice;
        Press(panel,"按当前选择固定");
        Checks.Check(updated.Same(example.Picker)&&!example.Alert,"explicit update uses picker");
        example.Guard=ModelChoice.Empty;panel.Render(example);
        Png(panel.Flyout(4),328,double.PositiveInfinity,"pending-hover",2);
        Press(panel,"子代理筛选 · 待核对");
        Png(panel.Full,356,790,"pending-agents",2);
        Checks.Check(AutomationProperties.GetItemStatus(FindLink(panel.Full,"子代理筛选 · 待核对"))=="已选择","pending filter");
        var dir=Directory.CreateDirectory(Path.Combine(Path.GetTempPath(),"pulse-preview-"+Guid.NewGuid().ToString("N")));
        try{
            var view=RoutingChecks.Fixture(dir.FullName,128);
            var model=new ModelChoice("gpt-6.3-astra","max");
            view.Picker=view.Before=model;
            var ui=new Dashboard();ui.Render(view);ui.Fit(380);
            var hover=ui.Flyout(4);
            Png(hover,328,double.PositiveInfinity,"route-hover",2);
            int target=0;ui.Details=page=>target=page;
            var link=FindLink(hover,"展开路由");
            Checks.Check(link!=null,"context hover routing link");
            link.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Checks.Check(target==7,"routing link target");
            ui.Go(7);Png(ui.Full,356,812,"route-example",2);
            Png(Dashboard.NoticeCard(view),328,double.PositiveInfinity,"route-notice",2);
            Png(ui.SelectorPreview(),double.PositiveInfinity,46,"route-strip",3);
            ModelChoice guard=ModelChoice.Empty;ui.SetGuard=choice=>guard=choice;
            Press(ui,"固定当前配置");Checks.Check(guard.Same(model),"set guard");
            view.Guard=guard;
            view.Picker=new ModelChoice("gpt-6.2-sol","low");ui.Render(view);
            Checks.Check(view.PreferenceDiffers&&view.Alert&&Dashboard.NoticeText(view).StartsWith("子代理 "),"real agent issue wins over preference");
            Png(ui.Full,356,812,"route-guard",2);
            Press(ui,"取消固定");Checks.Check(!guard.Known,"unset guard");
            Press(ui,"下一页子代理");Press(ui,"上一页子代理");
            Press(ui,"子代理筛选 · 待核对");ui.Render(view);
            Checks.Check(FindLink(ui.Full,"下一页子代理")==null,"only one pending child among 128");
            Press(ui,"子代理筛选 · 差异");ui.Render(view);
            ui.Full.Measure(new Size(356,790));ui.Full.Arrange(new Rect(0,0,356,790));ui.Full.UpdateLayout();
            Checks.Check(AutomationProperties.GetItemStatus(FindLink(ui.Full,"子代理筛选 · 差异"))=="已选择","filter survived refresh");
            Press(ui,"子代理筛选 · 全部");Press(ui,"子代理筛选 · 本轮");
            Console.WriteLine("PASS | route hover, guard buttons, 128-agent pagination and filter refresh");
        }finally{
            if(dir.Parent.FullName.TrimEnd('\\')==Path.GetFullPath(Path.GetTempPath()).TrimEnd('\\')&&dir.Name.StartsWith("pulse-preview-",StringComparison.Ordinal))dir.Delete(true);
        }
    }
    [STAThread] static void Main(){
        try{
            RenderOptions.ProcessRenderMode=System.Windows.Interop.RenderMode.SoftwareOnly;
            var app=new Application();var reader=new Catalog(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile),".codex"));
            reader.Refresh();var v=reader.Read("",DateTime.Now);
            foreach(var process in System.Diagnostics.Process.GetProcessesByName("ChatGPT"))using(process){
                if(process.MainWindowHandle==IntPtr.Zero)continue;
                var routes=new DesktopRoutes();long h=process.MainWindowHandle.ToInt64();string id=routes.Read(process.Id,h);
                var active=reader.ForPanel(routes.Pool(h),DateTime.Now,id);if(active.Current!=null)v=active;
            }
            Checks.Report(v);
            var ui=new Dashboard();
            if(v.Current!=null)v.Current.Title="Codex · 示例对话";
            ui.Render(v);Png(ui.Full,356,double.PositiveInfinity,"main");Png(ui.Mini,double.PositiveInfinity,double.PositiveInfinity,"mini");
            InteractionChecks.Run();
            foreach(int room in new[]{382,260,130,74}){
                ui.Fit(room);var outer=new Border{Child=ui.Mini,Background=new SolidColorBrush(Color.FromRgb(52,52,53)),Height=36,Width=room};
                ui.Mini.HorizontalAlignment=HorizontalAlignment.Right;
                Png(outer,room,36,"strip"+room);
                Checks.Check(ui.Mini.ActualWidth<room,"strip clears controls");
                Console.WriteLine("strip fields "+ui.StripLevel+" width "+ui.Mini.ActualWidth);
                outer.Child=null;
            }
            ui.Fit(382);
            var collection=new System.Windows.Controls.Primitives.UniformGrid{Columns=2,Rows=2,Background=new SolidColorBrush(Color.FromRgb(16,17,19))};
            for(int n=1;n<=4;n++){
                var detail=ui.Flyout(n);Png(detail,Dashboard.FlyWidth,double.PositiveInfinity,"hover"+n);
                var slot=new StackPanel{VerticalAlignment=VerticalAlignment.Center,Margin=new Thickness(12)};
                slot.Children.Add(detail);
                var strip=new Dashboard();strip.Render(v);strip.Fit(382);strip.Highlight(n);
                var bar=new Border{Background=new SolidColorBrush(Color.FromRgb(52,52,53)),Child=strip.Mini,Padding=new Thickness(4),CornerRadius=new CornerRadius(12),Margin=new Thickness(0,8,0,0),HorizontalAlignment=HorizontalAlignment.Center};
                slot.Children.Add(bar);collection.Children.Add(slot);
            }
            Png(collection,712,double.PositiveInfinity,"four");
            if(v.Current!=null){
                var preview=new Dashboard();preview.Render(v);
                Png(preview.SelectorPreview(),double.PositiveInfinity,46,"selector",3);
                var pair=new System.Windows.Controls.Primitives.UniformGrid{Columns=2,Rows=1,Background=new SolidColorBrush(Color.FromRgb(16,17,19))};
                var second=v.Choices.FirstOrDefault(x=>x.Model!=""&&x.Model!=v.Current.Model);
                if(second!=null){
                    foreach(string id in new[]{v.Current.Id,second.Id}){
                        var snapshot=reader.Read("",DateTime.Now,id);var card=new Dashboard();card.Render(snapshot);
                        var content=card.Flyout(4);content.Margin=new Thickness(10);
                        pair.Children.Add(content);
                    }
                    Png(pair,696,double.PositiveInfinity,"models");
                }
            }
            ui.Fit(0);
            Png(ui.Full,356,670,"short",1);if(v.Current!=null)Navigate(ui);
            foreach(int i in new[]{2,3,4,5,6,7}){ui.Go(i);Png(ui.Full,356,820,"page"+i,1);}
            RoutePreview();
            var prev=v.Choices.FirstOrDefault(x=>x.Completed>0);
            if(prev!=null){ui.Page=0;var v2=reader.Read(prev.Id,DateTime.Now);v2.Current.Title="Codex · 已完成的会话";ui.Render(v2);Png(ui.Full,356,double.PositiveInfinity,"prev",1);}
            ui.Page=0;ui.Render(new View());Png(ui.Full,356,480,"empty",1);
            var demo=new Log{Title="还没有请求",Model="gpt-6.3-astra"};
            ui.Render(new View{Current=demo});Png(ui.Full,356,double.PositiveInfinity,"wait",1);
            Console.WriteLine("Rendering OK");
        }catch(Exception e){Console.Error.WriteLine(e.ToString());Environment.ExitCode=1;}
    }
}
}
#endif
