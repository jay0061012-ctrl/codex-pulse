#if WINDOW_TEST
using System;
using System.IO;
using System.Windows;
using System.Windows.Media;
using System.Windows.Controls;
using System.Windows.Automation;
using System.Windows.Input;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using System.Runtime.InteropServices;
using D=System.Drawing;
namespace Pulse {
internal partial class Dashboard {
    internal bool PanelBuilt {get{return full!=null;}}
}
internal partial class Companion {
    private static void Require(bool ok,string message){if(!ok)throw new Exception(message);}
    private static string ReadLabels(DependencyObject d){
        var t=d as TextBlock;if(t!=null)return t.Text+" ";
        string s="";
        for(int i=0;i<VisualTreeHelper.GetChildrenCount(d);i++)s+=ReadLabels(VisualTreeHelper.GetChild(d,i));
        return s;
    }
    static int CountWeekDashes(DependencyObject node){
        var b=node as Border;
        var brush=b==null?null:b.Background as SolidColorBrush;
        int count=brush!=null&&brush.Color==Color.FromRgb(255,199,109)?1:0;
        for(int i=0;i<VisualTreeHelper.GetChildrenCount(node);i++)
            count+=CountWeekDashes(VisualTreeHelper.GetChild(node,i));
        return count;
    }
    static void VerifyPersistent(){
        var ui=new Dashboard();
        var choice=new ModelChoice("gpt-6.3-astra","persistent");
        var turn=new TurnRoute{Context=choice,Update=ModelChoice.FromRequest("","disabled")};
        turn.Response(choice.Model,1);
        var v=new View{Current=new Log{Route=turn},Picker=choice};
        var dispatch=ModelChoice.FromRequest(choice.Model,"disabled");
        v.Agents.Add(new AgentRoute{Id="a",Path="/root/worker",State="已完成",Current=true,Dispatch=dispatch,Check=new RouteCheck(turn,dispatch)});
        ui.Render(v);ui.Go(7);
        ui.Full.Measure(new Size(356,812));ui.Full.Arrange(new Rect(0,0,356,812));ui.Full.UpdateLayout();
        string labels=ReadLabels(ui.Full);
        Require(!v.Alert&&labels.Contains("Persistent")&&labels.Contains("差异 0")&&!labels.Contains("Disabled"),"Persistent UI");
        Require(Descendants<TextBlock>(ui.Full).Count(x=>x.Text=="不适用")==3,"no fixed effort in picker, main and child");
        Require(Descendants<TextBlock>(ui.Full).Count(x=>x.Text=="运行模式")==3,"three explicit mode labels");
        Require(Descendants<TextBlock>(ui.Full).Count(x=>x.Text.Contains("Persistent")&&Convert.ToString(x.ToolTip).Contains("disabled"))>=2,"request alias tooltips");
        Func<string> peek=()=>{
            var fly=ui.Flyout(4);fly.Measure(new Size(328,700));fly.Arrange(new Rect(0,0,328,700));fly.UpdateLayout();
            return ReadLabels(fly);
        };
        string text=peek();
        Require(text.Contains("运行模式 Persistent")&&text.Contains("固定思考强度 不适用"),"Persistent hover classification");
        v.Agents.Clear();turn.Context=new ModelChoice(choice.Model,"ultra");turn.Update=ModelChoice.Empty;
        text=peek();
        Require(text.Contains("运行模式 Ultra")&&text.Contains("固定思考强度 未知"),"Ultra unknown independently");
        turn.Update=ModelChoice.FromRequest("","xhigh");text=peek();
        Require(text.Contains("运行模式 Ultra")&&text.Contains("固定思考强度 XHigh")&&!v.Alert,"Ultra observed strength");
        v.Guard=choice;v.Picker=v.Before=turn.Context;
        ui.Render(v);
        ui.Full.Measure(new Size(356,812));ui.Full.Arrange(new Rect(0,0,356,812));ui.Full.UpdateLayout();
        labels=ReadLabels(ui.Full);
        Require(v.PreferenceDiffers&&!v.Alert&&labels.Contains("全局固定值")&&labels.Contains("记录型号一致")&&labels.Contains("本机记录未提供")&&
            !labels.Contains("模式不符")&&!labels.Contains("→"),"preference must not create a route change");
        Require(peek().Contains("固定值不同")&&Dashboard.NoticeText(v).Contains("全局固定值"),"preflight visible separately");
        v.Before=choice;
        Require(Dashboard.NoticeText(v).Contains("模式不符")&&!Dashboard.NoticeText(v).Contains("强度不符"),"mode warning");
        Require(peek().Contains("模式不符")&&Dashboard.NoticeText(v).Contains("Persistent  →  Ultra"),"real route warning wins");
        Console.WriteLine("PASS | mode and strength labels in picker, main, child, hover and alerts");
    }
    static void VerifyCompact(){
        var panel=new Dashboard();
        const string model="gpt-6.3-astra";
        var choice=new ModelChoice(model,"max");
        var route=new TurnRoute{Context=choice};route.Response(model,1);
        var v=new View{Current=new Log{Model=model,Route=route,Window=1000,Context=100,Id="main"},Picker=choice};
        int reads=0;
        panel.ReadStartupOptions=()=>reads++;
        panel.Render(v,false);panel.Fit(380);
        Require(!panel.PanelBuilt&&reads==0,"compact startup created the dashboard or read startup options");
        panel.Go(7);
        Require(panel.PanelBuilt&&reads==0,"opening routes read startup options");
        panel.Go(4);panel.Render(v);
        Require(reads==1,"refresh re-read startup options");
        panel.Go(0);panel.Go(4);
        Require(reads==2,"reopening settings missed startup options");
        panel.Go(7);panel.Render(v,false);
        Console.WriteLine("PASS | compact startup defers the dashboard and reads startup options only on entering settings");
        var pixels=panel.Mini.Child;
        for(int i=1;i<=100;i++){
            var next=new View{Current=v.Current.Snapshot(),Picker=choice};next.Current.Turns=i;
            panel.Render(next,false);v=next;
            Require(panel.Mini.Child==pixels,"unrelated counter invalidated the strip");
        }
        Require(!ReadLabels(panel.Full).Contains("主会话"),"hidden dashboard retained content");
        var flyout=panel.Flyout(4);
        flyout.Measure(new Size(328,750));flyout.Arrange(new Rect(0,0,328,750));flyout.UpdateLayout();
        Require(ReadLabels(flyout).Contains("100 轮"),"stale compact hover");
        v.Current.Context=900;panel.Render(v,false);Require(panel.Mini.Child!=pixels,"context ring stale");
        pixels=panel.Mini.Child;
        v.Guard=new ModelChoice(model,"persistent");panel.Render(v,false);
        Require(panel.Mini.Child!=pixels&&v.PreferenceDiffers,"preflight marker");
        pixels=panel.Mini.Child;
        v.Current.Route.Change=new FingerprintChange(model,"fp_A","fp_B",2);panel.Render(v,false);
        Require(!v.Alert&&panel.Mini.Child!=pixels&&v.FingerprintChanged,"stamp warning replaces preflight marker");
        pixels=panel.Mini.Child;panel.Render(v,false);
        Require(panel.Mini.Child==pixels,"stable stamp warning should reuse the strip");
        v.Current.Route.Response("gpt-6.2-sol",2);panel.Render(v,false);
        Require(v.Alert&&panel.Mini.Child!=pixels,"real alert priority");
        v.Quota=new Limits(null,1);
        var q=new WindowLimit{Minutes=10080,Remaining=54};v.Quota.Values.Add(q);panel.Render(v,false);
        pixels=panel.Mini.Child;q.Reset=1;panel.Render(v,false);
        Require(panel.Mini.Child!=pixels,"expired quota stale");
        panel.Go(7);panel.Full.Measure(new Size(356,812));panel.Full.Arrange(new Rect(0,0,356,812));panel.Full.UpdateLayout();
        Require(ReadLabels(panel.Full).Contains("模型不符"),"stale expanded page");
        Require(ModelTracker.PollDelay(false,false)<450&&ModelTracker.PollDelay(true,true)<ModelTracker.PollDelay(true,false)&&
            ModelTracker.PollDelay(true,false)<ModelTracker.PollDelay(false,false),"tracking intervals");
        Console.WriteLine("PASS | 100 compact refreshes without redraw, live hover, warning priority, quota expiry, reopen");
    }
    void VerifyScrollMemory(){
        Func<string,View> snapshot=id=>new View{Current=new Log{Id=id,Account="fixture",Model="gpt-6.3-astra",Context=100,Window=1000}};
        var area=new D.Rectangle(0,0,(int)(700*dpi),(int)(400*dpi));
        var slot=new D.Rectangle(250,area.Height/2,40,30);
        ui.Render(snapshot("a"),false);ShowCard(4,slot,area);fly.UpdateLayout();
        var scroll=fly.Content as ScrollViewer;
        Require(scroll!=null&&scroll.ScrollableHeight>45,"card should be clipped");
        scroll.ScrollToVerticalOffset(42);fly.UpdateLayout();
        var content=scroll.Content;
        for(int i=0;i<12;i++){slot.X+=4;ShowCard(4,slot,area);}
        Require(scroll.Content==content&&fly.Content==scroll,"card rebuilt on translation");
        for(int i=0;i<3;i++){
            ui.Render(snapshot("a"),false);ShowCard(4,slot,area);fly.UpdateLayout();
            Require(scroll.Content!=content&&Math.Abs(scroll.VerticalOffset-42)<1,"scroll lost on refresh");
            content=scroll.Content;
        }
        ui.Render(snapshot("b"),false);ShowCard(4,slot,area);fly.UpdateLayout();
        Require(scroll.VerticalOffset==0,"scroll leaked to another chat");
        area.Height*=3;ShowCard(4,slot,area);fly.UpdateLayout();
        Require(fly.Content is Border,"clipping not removed");
        area.Height/=3;ShowCard(4,slot,area);fly.UpdateLayout();
        Require(fly.Content is ScrollViewer,"clipping not restored");
        Console.WriteLine("PASS | stationary contents on movement, clipping transitions, scroll preservation and navigation reset");
    }
    static void VerifyStatusBars(){
        var screen=new D.Rectangle(0,0,3840,2070);
        var panel=new D.Rectangle(2925,40,890,1975);
        var bar=new D.Rectangle(3110,160,362,64);
        var fit=ClearStatusBar(panel,bar,screen,2.5,true);
        Require(fit.Top>=bar.Bottom+15&&fit.Bottom==panel.Bottom&&fit.Left==panel.Left&&fit.Width==panel.Width,"top bar and anchored dashboard");
        Require(ClearStatusBar(fit,bar,screen,2.5,true)==fit,"no repeated shift");
        var toast=new D.Rectangle(2975,145,820,228);
        fit=ClearStatusBar(toast,bar,screen,2.5,false);
        Require(fit.Size==toast.Size&&!fit.IntersectsWith(bar)&&screen.Contains(fit),"notice preserves height");
        bar.Y=1900;
        fit=ClearStatusBar(panel,bar,screen,2.5,true);
        Require(fit.Top==panel.Top&&fit.Bottom<=bar.Top-15,"bottom bar");
        screen.X=-3840;panel.X-=3840;bar.X-=3840;bar.Y=960;
        fit=ClearStatusBar(panel,bar,screen,2.5,true);
        Require(fit.Right<=bar.Left-15&&fit.Size==panel.Size&&screen.Contains(fit),"side fit on negative monitor");
        int count=0;
        foreach(var live in StatusBars()){
            count++;
            var area=System.Windows.Forms.Screen.FromRectangle(live).WorkingArea;
            var test=new D.Rectangle(area.Right-25,area.Top+25,890,Math.Min(1975,area.Height-50));
            test.X-=test.Width;
            var adjusted=ClearStatusBar(test,live,area,2.5,true);
            Console.WriteLine("Status bar | visible {0}, overlap before {1}, after {2}, height {3}",live.Size,test.IntersectsWith(live),adjusted.IntersectsWith(live),adjusted.Height);
        }
        Console.WriteLine("PASS | status bar avoidance, anchored panel, negative monitor, notice / live bars {0}",count);
    }
    static void VerifyWeeklyQuota(){
        var panel=new Dashboard();
        var limits=new Limits(null,DateTimeOffset.Now.ToUnixTimeMilliseconds());
        limits.Values.Add(new WindowLimit{Minutes=10080,Remaining=83,Reset=limits.At/1000+390300});
        var v=new View{Current=new Log(),Quota=limits};
        foreach(int pct in new[]{65,0,1,50,99,100,-1}){
            v.Forecast=pct<0?null:new Week{Marker=pct,Used=17,Today=7};
            panel.Render(v);
            // At 65% the old legend aligned with the guide. Check the entire card.
            foreach(int page in new[]{0,6,3}){
                FrameworkElement card;
                if(page==3)card=panel.Flyout(3);
                else{panel.Go(page);card=panel.Full;}
                card.Measure(new Size(card.Width,1200));
                card.Arrange(new Rect(0,0,card.Width,1200));card.UpdateLayout();
                int dashes=CountWeekDashes(card);
                Require(dashes==(pct<0?0:4),"weekly marker on page "+page+" at "+pct+"% has "+dashes+" dashes");
                string text=ReadLabels(card);
                Require(text.Contains("83%")&&(pct<0?!text.Contains("本周时间剩余"):text.Contains("本周时间剩余 "+pct+"%")),"weekly quota labels");
            }
        }
        Console.WriteLine("PASS | single weekly guide and labels in dashboard, details and hover, including missing forecast");
    }
    static IEnumerable<T> Descendants<T>(DependencyObject d) where T:DependencyObject{
        if(d is T)yield return (T)d;
        for(int i=0;i<VisualTreeHelper.GetChildrenCount(d);i++)
            foreach(var item in Descendants<T>(VisualTreeHelper.GetChild(d,i)))yield return item;
    }
    static void VerifyTrend(){
        var ui=new Dashboard();var date=new DateTime(2026,12,17);
        var v=new View{Current=new Log{Id="A",Account="test"},Date=date};
        v.QuotaTrend=new Lazy<Dictionary<DateTime,List<double>>>(()=>new Dictionary<DateTime,List<double>>{
            {date.AddDays(-6),new List<double>{0}}, {date.AddDays(-5),new List<double>{10}},
            {date.AddDays(-3),new List<double>{54,15}}, {date.AddDays(-2),new List<double>{8}},
            {date.AddDays(-1),new List<double>{2}}, {date,new List<double>{7}}});
        Action layout=delegate{
            ui.Full.Measure(new Size(356,790));ui.Full.Arrange(new Rect(0,0,356,790));ui.Full.UpdateLayout();
        };
        Func<string,Button> button=name=>Descendants<Button>(ui.Full)
            .Single(b=>b.Focusable&&AutomationProperties.GetName(b)==name);
        Action<string> click=name=>{
            button(name).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            layout();
        };
        ui.Render(v);ui.Go(6);layout();
        Require(!v.QuotaTrend.IsValueCreated,"collapsed trend loaded history");
        click("展开7 天消耗趋势");
        Require(ReadLabels(ui.Full).Contains("69%")&&ReadLabels(ui.Full).Contains("今天 7%"),"daily values or date missing");
        Require(Descendants<System.Windows.Shapes.Polyline>(ui.Full).Select(l=>l.Points.Count).SequenceEqual(new[]{2,4}),"line bridged missing data");
        Require(Descendants<Border>(ui.Full).Any(b=>AutomationProperties.GetName(b).Contains("54% + 15%")),"missing cycle breakdown");
        click("上周一至周日");ui.Render(v);layout();
        Require(AutomationProperties.GetItemStatus(button("上周一至周日"))=="已选择","range lost during refresh");
        click("含今天的近 7 天");click("收起7 天消耗趋势");
        Require(!ReadLabels(ui.Full).Contains("69%"),"collapse failed");
        click("展开7 天消耗趋势");ui.Go(0);ui.Go(6);layout();button("展开7 天消耗趋势");
        click("展开7 天消耗趋势");ui.Render(new View{Current=new Log{Id="B",Account="other"},Date=date});layout();
        click("展开7 天消耗趋势");
        Require(ReadLabels(ui.Full).Contains("暂无额度记录")&&!ReadLabels(ui.Full).Contains("69%"),"empty account leaked history");
        Console.WriteLine("PASS | collapsed trend / WPF toggles / gaps / tooltip / refresh / account change");
    }
    static Window TestWindow(double w,double h){
        var window=new Window{Width=w,Height=h,Left=32,Top=32,WindowStyle=WindowStyle.None,ResizeMode=ResizeMode.NoResize,
            ShowInTaskbar=false,ShowActivated=false,AllowsTransparency=true,Opacity=0,IsHitTestVisible=false};
        // ShowActivated only applies at creation. Keep the invisible host out
        // of Windows' fallback activation list when another program closes.
        var hTest=new System.Windows.Interop.WindowInteropHelper(window).EnsureHandle();
        SetStyleOf(hTest,-20,new IntPtr(StyleOf(hTest,-20).ToInt64()|0x08000080L));
        return window;
    }
    static void AwaitControl(Func<bool> done,string message){
        var elapsed=System.Diagnostics.Stopwatch.StartNew();
        while(!done()&&elapsed.ElapsedMilliseconds<1600){
            System.Windows.Forms.Application.DoEvents();Thread.Sleep(2);
        }
        Require(done(),message);
    }
    [System.Runtime.InteropServices.DllImport("user32.dll")]
    static extern IntPtr GetParent(IntPtr h);
    [System.Runtime.InteropServices.DllImport("user32.dll")]
    static extern bool PostMessage(IntPtr h,int msg,IntPtr w,IntPtr l);
    [DllImport("user32.dll")]static extern IntPtr SendMessage(IntPtr h,int msg,IntPtr w,IntPtr l);
    void VerifyMovableStrip(){
        var other=new Companion{ui=new Dashboard{Follow=false},win=TestWindow(124,33)};
        other.hwnd=new System.Windows.Interop.WindowInteropHelper(other.win).Handle;
        other.InitHover();other.Bind();
        try{
            Require(other.hwnd!=IntPtr.Zero&&Pid(other.hwnd)==pid,"movable test handle");
            var value=SendMessage(other.hwnd,0x21,other.hwnd,new IntPtr((0x201<<16)|1));
            Require(value.ToInt32()==3,"movable strip can activate");
            bool handled=false;other.open=true;
            other.StripActivation(other.hwnd,0x21,IntPtr.Zero,IntPtr.Zero,ref handled);
            Require(!handled,"expanded dashboard could not take focus");
        }finally{other.shutdown=true;other.win.Close();}
        Console.WriteLine("PASS | movable strip declines activation, expanded window retains normal activation");
    }
    void VerifyClicks(){
        IntPtr handle=StripHandle;R r;
        Require(Pid(handle)==pid&&GetParent(handle)==host&&Pid(host)==pid,"test windows only");
        Require(GetWindowRect(handle,out r),"click test bounds");
        // Drive the child with synthetic coordinates, never the user's cursor.
        var interval=pointer.Interval;pointer.Interval=TimeSpan.FromMinutes(1);
        var old=ui.Details;var requests=new List<int>();
        ui.Details=requests.Add;
        try{
            var choice=new ModelChoice("gpt-6.3-astra","max");
            var turn=new TurnRoute{Context=choice};turn.Response(choice.Model,1);
            var normal=new View{Picker=choice,Current=new Log{Route=turn}};
            var pref=new View{Picker=choice,Guard=new ModelChoice(choice.Model,"persistent"),Current=normal.Current};
            var mismatch=new View{Before=new ModelChoice("gpt-6.2-sol","max"),Current=normal.Current};
            Require(pref.PreferenceDiffers&&!pref.Alert&&mismatch.Alert,"invalid alert fixtures");
            foreach(var view in new[]{normal,pref,mismatch,new View{Desktop=true}})
            for(int i=1;i<=4;i++){
                ClearHover();ui.Render(view,false);requests.Clear();
                int x=(int)Math.Round(r.Width*.5+(i-2.5)*ui.Pitch*dpi);
                var xy=new IntPtr(x|((r.Height/2)<<16));
                Require(PostMessage(handle,0x201,new IntPtr(1),xy)&&PostMessage(handle,0x202,IntPtr.Zero,xy),"post click");
                AwaitControl(()=>shown==i||requests.Count!=0,"no card after click");
                Require(shown==i&&fly.IsVisible&&!open&&pointer.IsEnabled&&requests.Count==0,"icon skipped the basic card");
                fly.UpdateLayout();
                if(view.Current==null)Require(ReadLabels(fly).Contains(new[]{"生成速度","用量与缓存","剩余额度","上下文窗口"}[i-1]),"unidentified loading card");
                var buttons=Descendants<Button>(fly).Where(b=>AutomationProperties.GetName(b).StartsWith("展开")).ToArray();
                Require(buttons.Length==(i==4?2:1),"wrong expand controls");
                foreach(var b in buttons){
                    Require(b.ClickMode==ClickMode.Release&&b.ActualHeight>=28&&b.ActualWidth>60,"expand hit target");
                    b.RaiseEvent(new MouseButtonEventArgs(Mouse.PrimaryDevice,1,MouseButton.Left){RoutedEvent=UIElement.MouseLeftButtonUpEvent});
                    Require(requests.Count==0,"stray release opened details");
                    b.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                    int dest=AutomationProperties.GetName(b)=="展开路由"?7:view.Current==null?1:new[]{0,5,2,6,3}[i];
                    Require(requests.Count==1&&requests[0]==dest,"expand wrong target");
                    requests.Clear();
                }
            }
        }finally{ClearHover();pointer.Interval=interval;ui.Details=old;}
        Console.WriteLine("PASS | 16 native clicks open only basic cards, explicit expand targets, stray releases ignored");
    }
    void VerifyMovingClicks(){
        var handle=StripHandle;
        Require(Pid(handle)==pid&&GetParent(handle)==host&&Pid(host)==pid,"local click test only");
        var interval=pointer.Interval;pointer.Interval=TimeSpan.FromMinutes(1);
        var callback=ui.Details;int details=0;
        ui.Details=page=>details++;
        Action<int> layout=pitch=>{
            dock.Left=dock.LastIcon-(int)Math.Ceiling((3.5*pitch+1)*dpi);
            Position();WaitForLayout();
            Require(StripHandle==handle&&ui.Pitch==pitch,"unexpected layout during click");
        };
        Func<int,D.Point> center=i=>{
            R r;Require(GetWindowRect(handle,out r),"test strip vanished");
            return new D.Point(r.Left+(int)Math.Round(r.Width*.5+(i-2.5)*ui.Pitch*dpi),r.Top+r.Height/2);
        };
        Action<int,D.Point> send=(msg,pt)=>{
            R r;Require(GetWindowRect(handle,out r)&&Pid(handle)==pid,"unexpected native child");
            // Signed client coordinates also cover a release beyond the resized left edge.
            if(msg==0x1f||msg==0x215){SendMessage(handle,msg,IntPtr.Zero,IntPtr.Zero);return;}
            var xy=new IntPtr(((pt.X-r.Left)&65535)|((pt.Y-r.Top)<<16));
            SendMessage(handle,msg,new IntPtr(msg==0x202?0:1),xy);
        };
        Action<int> check=i=>{
            AwaitControl(()=>shown==i||details!=0,"missed basic card "+i);
            Require(fly.IsVisible&&shown==i&&details==0,"wrong basic card "+i);
        };
        try{
            ui.Render(new View{Current=new Log{Id="movement",Model="gpt-6.3-astra"}},false);
            foreach(var mode in new[]{"normal","resize","jitter","expanded","pinned","double"})
            for(int i=1;i<=4;i++){
                ClearHover();layout(26);
                var pt=center(i);
                ui.Pinned=mode=="pinned";
                if(mode=="expanded"||ui.Pinned)SetOpen(true,false,2);
                send(mode=="double"?0x203:0x201,pt);
                if(mode=="resize")layout(20);
                if(mode=="jitter")pt.Offset((int)Math.Round(2.4*dpi),(int)Math.Round(2.4*dpi));
                send(0x202,pt);check(i);
                R bounds;GetWindowRect(handle,out bounds);
                InspectAt(pt,bounds);
                Require(shown==i&&open==ui.Pinned,"layout or pin changed the selected card");
                if(open)SetOpen(false,false);
            }
            // Rapid alternation and a second click on the visible card.
            for(int n=0;n<20;n++){
                int i=n%2+1;var pt=center(i);
                send(0x201,pt);send(0x202,pt);check(i);
                send(0x203,pt);send(0x202,pt);
                win.Dispatcher.Invoke(System.Windows.Threading.DispatcherPriority.Background,new Action(delegate{}));
                Require(shown==i&&details==0&&!open,"repeat skipped or expanded");
            }
            ClearHover();var first=center(1);
            send(0x201,first);send(0x200,center(2));send(0x202,first);
            send(0x201,first);send(0x1f,first);send(0x202,first);
            send(0x201,first);send(0x215,D.Point.Empty);send(0x202,first);
            send(0x201,first);send(0x202,center(2));
            win.Dispatcher.Invoke(System.Windows.Threading.DispatcherPriority.Background,new Action(delegate{}));
            Require(shown==0&&!open&&details==0,"drag, crossing or cancelled press opened a card");
        }finally{
            ClearHover();ui.Pinned=false;if(open)SetOpen(false,false);
            pointer.Interval=interval;ui.Details=callback;
        }
        Console.WriteLine("PASS | 24 clicks across resize, jitter, dashboard, pin and double click / 40 rapid speed and usage clicks / cancellation");
    }
    void WaitForLayout(){
        AwaitControl(delegate{
            R rect;
            var handle=StripHandle;
            if(handle==IntPtr.Zero||!GetWindowRect(handle,out rect)||!IsWindowVisible(handle))return false;
            return Math.Abs((rect.Left+rect.Right)*.5+1.5*ui.Pitch*dpi-dock.LastIcon)<=1&&
                Math.Abs((rect.Top+rect.Bottom)*.5-dock.ModelMid)<=1&&
                Math.Abs(rect.Width-Math.Min(4*ui.Pitch+2,3*ui.Pitch+20)*dpi)<=1.51;
        },"child did not reach expected model coordinates");
        Require(!win.IsVisible&&GetParent(StripHandle)==host&&GetAncestor(StripHandle,2)==host,"unembedded strip");
        Require(WindowChecks.EmptyClip(StripHandle),"test strip lost its empty clip");
        Require((StyleOf(StripHandle,-16).ToInt64()&0x40000000)!=0&&(StyleOf(StripHandle,-20).ToInt64()&8)==0,"expected non-topmost WS_CHILD");
    }
    void VerifyAnchor(){
        // Use two invisible, non-activating windows belonging to the test
        // process. Feed known model baselines to the release positioning code.
        var foreground=GetForegroundWindow();
        var frame=TestWindow(700,430);frame.Show();
        host=new System.Windows.Interop.WindowInteropHelper(frame).Handle;hostPid=pid;
        VerifyNotice(foreground);
        win=TestWindow(106,32);
        hwnd=new System.Windows.Interop.WindowInteropHelper(win).EnsureHandle();
        inline=new InlineControl(InlineMouse);
        Position();Require(!CanShow(),"inline without a verified picker");
        int n=0;IntPtr first=IntPtr.Zero;
        foreach(int x in new[]{470,496,470})foreach(bool native in new[]{false,true,false}){
            dock.Picker=lastFrame.Left+(int)Math.Round(x*dpi);
            dock.LastIcon=Dock.LastCenter(dock.Picker,dpi,native);dock.Left=lastFrame.Left+(int)(110*dpi);
            dock.ModelMid=lastFrame.Top+(int)Math.Round(335*dpi);aligned=true;nextAlign=DateTime.MaxValue;
            PlaceStrip();Require(CanShow(),"anchor reacquisition");WaitForLayout();
            if(first==IntPtr.Zero)first=StripHandle;
            Require(first==StripHandle,"recreated child on motion");
            R actual;GetWindowRect(first,out actual);
            Require(actual.Right<=dock.Picker-(int)Math.Floor(9.6*dpi),"model button overlap");
            var row=(Panel)ui.Mini.Child;
            Require(row.Children.Count==4,"four model-adjacent icons");
            for(int i=0;i<4;i++){
                var b=(FrameworkElement)row.Children[i];
                var pt=b.TranslatePoint(new Point(b.ActualWidth*.5,b.ActualHeight*.5),ui.Mini);
                var center=new Point((actual.Left+actual.Right)*.5+(pt.X-ui.Mini.ActualWidth/2)*dpi,
                    (actual.Top+actual.Bottom)*.5+(pt.Y-ui.Mini.ActualHeight/2)*dpi);
                double expected=dock.LastIcon-(3-i)*ui.Pitch*dpi;
                Require(Math.Abs(center.X-expected)<=1&&Math.Abs(center.Y-dock.ModelMid)<=1,"icon not aligned "+center+" expected "+expected+","+dock.ModelMid);
                n++;
            }
            aligned=filter.Update(dock,null,aligned,false,dpi,timer.ElapsedMilliseconds+10000);
            Position();Require(StripVisible&&CanShow(),"temporary tracking gap hid strip");
        }
        var span=D.Rectangle.Empty;
        for(int i=0;i<100;i++){
            frame.Width=i%2==0?530:700;frame.Left=32+(i%3)*18;frame.UpdateLayout();
            Position();WaitForLayout();
            Require(CanShow()&&StripVisible&&StripHandle==first,"host resize hid or recreated strip");
            R bounds;GetWindowRect(first,out bounds);
            var current=D.Rectangle.FromLTRB(bounds.Left,bounds.Top,bounds.Right,bounds.Bottom);
            span=i==0?current:D.Rectangle.Union(span,current);
        }
        Require(WindowChecks.IconFrames>0,"no test icon data was rendered");
        Console.WriteLine("PASS | 100 clipped placements {0}, {1} icon frames cleared before upload",span,WindowChecks.IconFrames);
        foreach(int pitch in new[]{26,18,14,10,8,12,26}){
            dock.Left=dock.LastIcon-(int)Math.Ceiling((3.5*pitch+1)*dpi);
            Position();WaitForLayout();
            Require(ui.Inline&&ui.Pitch==pitch&&StripVisible&&((Panel)ui.Mini.Child).Children.Count==4,"narrow toolbar");
        }
        Require(first==StripHandle,"child handle changed");
        VerifyClicks();
        VerifyMovingClicks();
        Console.WriteLine("PASS | WS_CHILD / 100 moves and resizes / compact widths / 10s missing position / same HWND");
        var signal=new ComposerPresence();
        Require(!signal.Visible,"showed before verifying composer");
        Require(signal.Observe(true,20,0)&&signal.Visible,"composer missing");
        Require(!signal.Observe(false,19,10)&&signal.Visible,"flicker during layout");
        Require(!signal.Observe(true,10,100)&&signal.Visible,"prompt hid strip");
        Require(!signal.Observe(false,0,2500)&&signal.Visible,"incomplete UIA tree hid strip");
        Require(!signal.Observe(false,25,2550)&&signal.Observe(false,26,2700)&&!signal.Visible,"missing composer");
        Require(signal.Observe(true,12,2710)&&signal.Visible,"failed to return to chat");
        for(int i=0;i<4;i++){
            SettingsPage(true);PlaceStrip();
            AwaitControl(()=>!IsWindow(first)&&StripHandle==IntPtr.Zero,"settings left a child behind");
            Require(!CanShow()&&!win.IsVisible,"settings revived cached strip");
            for(int j=0;j<10;j++)PlaceStrip();
            Require(StripHandle==IntPtr.Zero,"settings repaint revived strip");
            SettingsPage(false);PlaceStrip();WaitForLayout();first=StripHandle;
        }
        Console.WriteLine("PASS | no strip in settings, repeated refresh, return to chat / transient missing controls");
        RequireNoActivation(foreground,"anchor test changed focus");
        Console.WriteLine("PASS | "+n+" WPF icon centres, model width / native ring at "+dpi+"x");
        inline.Clear();AwaitControl(()=>!IsWindow(first),"orphan control");
        inline.Dispose();
        win.Close();frame.Close();
    }
    void VerifyNotice(IntPtr foreground){
        var v=new View{Guard=new ModelChoice("gpt-6.3-astra","max"),Picker=new ModelChoice("gpt-6.2-sol","low")};
        ShowNotice(v);notice.UpdateLayout();
        long style=StyleOf(new System.Windows.Interop.WindowInteropHelper(notice).Handle,-20).ToInt64();
        Require(notice.IsVisible&&(style&0x080000A0L)==0x080000A0L&&!notice.IsHitTestVisible,"alert activation or mouse capture");
        Require(ReadLabels(notice).Contains("GPT-6.2 Sol")&&ReadLabels(notice).Contains("Max")&&
            ReadLabels(notice).Contains("发送前提醒")&&!ReadLabels(notice).Contains("路由检测"),"advisory labels");
        const long now=1700000000000;
        string prior=appliedRoute;
        var turn=new TurnRoute{Id="test",Started=now-250000,Context=v.Picker};
        turn.Response(v.Picker.Model,now-200000);
        v.Current=new Log{Id="test",Route=turn,At=now};
        turn.Change=new FingerprintChange(v.Picker.Model,"fp_A","fp_B",now-91000);
        appliedRoute=v.Current.Id;
        Require(!NewRouteNotice(v,"test",now),"later activity revived an old fingerprint");
        turn.Change=new FingerprintChange(v.Picker.Model,"fp_A","fp_B",now);
        Require(NewRouteNotice(v,"test",now)&&!NewRouteNotice(v,"test",now+10),"fingerprint notice deduplication");
        ShowNotice(v);notice.UpdateLayout();
        var labels=ReadLabels(notice);
        Require(labels.Contains("后端指纹变化")&&labels.Contains("fp_A")&&labels.Contains("fp_B")&&
            !labels.Contains("发送前提醒")&&!labels.Contains("已改路由"),"fingerprint is distinct from rerouting");
        turn.Response("gpt-6.3-astra",now);
        Require(v.Alert&&NewRouteNotice(v,"test",now)&&!NewRouteNotice(v,"test",now),"amber should not consume red warning");
        v.Current.At=now-200000;turn.Redirected=true;turn.RedirectAt=now;
        Require(NewRouteNotice(v,"test",now)&&!NewRouteNotice(v,"test",now+10),"fresh redirect after idle time");
        turn.From=v.Picker;turn.To=v.Guard;
        Require(NewRouteNotice(v,"test",now+20)&&!NewRouteNotice(v,"test",now+30),"new redirect pair within the same turn");
        ShowNotice(v);notice.UpdateLayout();labels=ReadLabels(notice);
        Require(labels.Contains("已改路由")&&!labels.Contains("后端指纹变化"),"stronger redirect notice");
        appliedRoute=prior;announced.Clear();
        RequireNoActivation(foreground,"notice stole focus");
        notice.Close();notice=null;
        Console.WriteLine("PASS | non-activating click-through warnings, fingerprint expiry, deduplication and red escalation");
    }
    static void VerifyLocalPicker(){
        foreach(var proc in System.Diagnostics.Process.GetProcessesByName("ChatGPT"))using(proc){
            var window=proc.MainWindowHandle;
            if(window==IntPtr.Zero||IsIconic(window)||!IsHost(proc))continue;
            using(var probe=new ModelTracker(delegate{})){
                probe.Follow(window,proc.Id,Math.Max(1,GetDpiForWindow(window)/96.0),false,true);
                var clock=System.Diagnostics.Stopwatch.StartNew();
                while(clock.ElapsedMilliseconds<2500){
                    var sample=probe.Selection(window);
                    if(sample!=null&&sample.Choice.Known){
                        Require(probe.Selection(IntPtr.Zero)==null,"selector leaked to another window");
                        Console.WriteLine("Live picker | {0}/{1} | sampled in {2} ms",sample.Choice.Model,sample.Choice.Selection,clock.ElapsedMilliseconds);
                        return;
                    }
                    Thread.Sleep(30);
                }
            }
        }
        Console.WriteLine("Live picker | no accessible model button in the current desktop view");
    }
    // Track every activation of a test-owned window, including a transient
    // activation between assertions. Other applications can switch normally.
    bool activated;
    int externalSwitches;
    void RequireNoActivation(IntPtr previous,string label){
        var current=GetForegroundWindow();
        Require(!activated&&(current==IntPtr.Zero||Pid(current)!=pid),label);
        if(current!=previous)externalSwitches++;
    }
    public void VerifyWindows(){
        ForegroundEvent watch=delegate{activated=true;};
        var hook=SetWinEventHook(3,3,IntPtr.Zero,watch,(uint)pid,0,0);
        Require(hook!=IntPtr.Zero,"could not observe test process activations");
        try{
            RunWindowChecks();
            System.Windows.Forms.Application.DoEvents();
            Require(!activated,"test window took focus between checks");
            Console.WriteLine("PASS | zero test activations, external focus changes observed at {0} checkpoints",externalSwitches);
        }finally{UnhookWinEvent(hook);GC.KeepAlive(watch);}
    }
    void RunWindowChecks(){
        VerifyLocalPicker();
        VerifyPersistent();
        VerifyCompact();
        VerifyMovableStrip();
        VerifyStatusBars();
        VerifyWeeklyQuota();
        VerifyTrend();
        var c=new Catalog(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile),".codex"));
        c.Refresh();ui=new Dashboard();ui.Render(c.Read("",DateTime.Now));ui.Fit(380);
        InitHover();MakeWindow();fly.Opacity=0;
        dpi=Math.Max(1,GetDpiForWindow(flyHandle)/96.0);
        R bar=new R{Left=(int)(104*dpi),Top=(int)(540*dpi),Right=(int)(210*dpi),Bottom=(int)(573*dpi)};
        IntPtr fg=GetForegroundWindow();
        var p=new D.Point((int)(118*dpi),(int)(556*dpi)); InspectAt(p,bar);
        Require(!fly.IsVisible,"early hover");
        Thread.Sleep(270);
        for(int i=0;i<4;i++){
            p.X=(int)((118+26*i)*dpi);InspectAt(p,bar);fly.UpdateLayout();
            R rect;GetWindowRect(flyHandle,out rect);
            Require(shown==i+1&&fly.IsVisible,"card did not appear");
            RequireNoActivation(fg,"changed focus");
            Require((StyleOf(flyHandle,-20).ToInt64()&0x08000000)!=0,"noactivate flag");
            Require(Math.Abs(rect.Width-flyBounds.Width)<=1&&Math.Abs(rect.Height-flyBounds.Height)<=1,"size mismatch");
            Require(rect.Bottom<=bar.Top,"position");
            Console.WriteLine("card "+shown+" "+rect.Width+"x"+rect.Height+" above strip at "+dpi+"x, no activation");
            InspectAt(new D.Point(p.X,(rect.Bottom+bar.Top)/2),bar);
            Thread.Sleep(140);InspectAt(new D.Point(p.X,rect.Bottom-18),bar);
            Require(shown==i+1,"card did not stay open");
        }
        InspectAt(new D.Point(5,5),bar);Thread.Sleep(136);InspectAt(new D.Point(5,5),bar);
        Require(!fly.IsVisible&&shown==0,"did not dismiss");InspectAt(p,bar);
        Require(fly.IsVisible&&shown==4,"warm reentry");
        var models=ui.V.Choices.Where(l=>l.Model!="").GroupBy(l=>l.Model).Take(2).Select(group=>group.First().Id).ToArray();
        foreach(var id in models.Concat(models.Reverse())){
            var v=c.Read("",DateTime.Now,id);var l=v.Current;ui.Render(v);InspectAt(p,bar);fly.UpdateLayout();
            string labels=ReadLabels(fly);
            string name=l.Model.Replace("gpt-","GPT-").Replace("-astra"," Astra").Replace("-sol"," Sol").Replace("-luna"," Luna");
            string cap=l.Window>=1000000?(l.Window/1e6).ToString("0.##")+"M":l.Window>=1000?(l.Window/1e3).ToString("0.#")+"K":l.Window.ToString();
            Require(displayed==v&&shown==4&&labels.Contains(name)&&labels.Contains("当前对话"),"hover model did not update");
            if(l.Window>0)Require(labels.Contains("/ "+cap+" tokens"),"hover window capacity did not update");
            Console.WriteLine("PASS | rendered context hover {0} {1}",name,cap);
        }
        ui.Render(c.Read("",DateTime.Now,""));InspectAt(p,bar);fly.UpdateLayout();
        Require(ReadLabels(fly).Contains("正在匹配")&&!ReadLabels(fly).Contains(" tokens"),"unmatched dialog retained old values");
        VerifyScrollMemory();
        RequireNoActivation(fg,"context switch changed focus");
        ClearHover();VerifyAnchor();fly.Close();Console.WriteLine("PASS | four popovers / switch / gap / dismissal / reentry");
    }
}
class WindowChecks {
    [DllImport("gdi32.dll")]static extern IntPtr CreateRectRgn(int x1,int y1,int x2,int y2);
    [DllImport("gdi32.dll")]static extern bool DeleteObject(IntPtr obj);
    [DllImport("user32.dll")]static extern int SetWindowRgn(IntPtr window,IntPtr region,bool redraw);
    [DllImport("user32.dll")]static extern int GetWindowRgn(IntPtr window,IntPtr region);
    internal static int IconFrames;
    internal static void ClipTestChild(IntPtr h){
        var empty=CreateRectRgn(0,0,0,0);
        if(empty==IntPtr.Zero)throw new InvalidOperationException("test clip creation failed");
        if(SetWindowRgn(h,empty,false)!=0)return; // USER32 owns the region on success.
        DeleteObject(empty);throw new InvalidOperationException("test clip failed");
    }
    internal static bool EmptyClip(IntPtr h){
        var region=CreateRectRgn(0,0,0,0);
        if(region==IntPtr.Zero)return false;
        try{return GetWindowRgn(h,region)==1;} // NULLREGION
        finally{DeleteObject(region);}
    }
    internal static void ClearTestPixels(byte[] pixels){
        if(pixels.Any(x=>x!=0))IconFrames++;
        Array.Clear(pixels,0,pixels.Length);
    }
    [STAThread] public static int Main(){
        try{RenderOptions.ProcessRenderMode=System.Windows.Interop.RenderMode.SoftwareOnly;
            new Application{ShutdownMode=ShutdownMode.OnExplicitShutdown};new Companion().VerifyWindows();return 0;}
        catch(Exception e){Console.WriteLine(e);return 1;}
    }
}
}
#endif

