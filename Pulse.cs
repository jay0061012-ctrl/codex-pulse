using System;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using System.Runtime.InteropServices;
using System.Diagnostics;
using System.Windows;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Threading;
using System.Windows.Input;
using System.Reflection;
using Microsoft.Win32;
using Forms=System.Windows.Forms;
using D=System.Drawing;
[assembly: AssemblyTitle("Codex Pulse")]
[assembly: AssemblyDescription("Local usage dashboard for Codex")]
[assembly: AssemblyVersion("2.9.9.0")]
namespace Pulse {
internal partial class Companion {
    const string RunKey=@"Software\Microsoft\Windows\CurrentVersion\Run";
    const string AppName="Codex Pulse";
    readonly string prefDir=Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),"CodexPulse");
    [StructLayout(LayoutKind.Sequential)]struct R { public int Left,Top,Right,Bottom;public int Width{get{return Right-Left;}} public int Height{get{return Bottom-Top;}}}
    [DllImport("user32.dll")]static extern IntPtr GetForegroundWindow();
    delegate void ForegroundEvent(IntPtr hook,uint code,IntPtr window,int obj,int child,uint thread,uint time);
    [DllImport("user32.dll")]static extern IntPtr SetWinEventHook(uint first,uint last,IntPtr lib,ForegroundEvent callback,uint process,uint thread,uint flags);
    [DllImport("user32.dll")]static extern bool UnhookWinEvent(IntPtr hook);
    ForegroundEvent foregroundEvent;
    IntPtr foregroundHook;
    [DllImport("user32.dll")]static extern IntPtr GetWindow(IntPtr h,uint command);
    [DllImport("user32.dll")]static extern IntPtr WindowFromPoint(D.Point point);
    [DllImport("user32.dll")]static extern IntPtr GetAncestor(IntPtr h,uint flags);
    [DllImport("user32.dll")]static extern IntPtr GetTopWindow(IntPtr parent);
    [DllImport("user32.dll",CharSet=CharSet.Unicode)]static extern IntPtr FindWindowEx(IntPtr parent,IntPtr after,string cls,string title);
    [DllImport("user32.dll",CharSet=CharSet.Unicode)]static extern int GetClassName(IntPtr h,System.Text.StringBuilder name,int capacity);
    [DllImport("user32.dll")]static extern bool IsWindow(IntPtr h);
    [DllImport("user32.dll")]static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")]static extern bool IsIconic(IntPtr h);
    [DllImport("user32.dll")]static extern bool GetWindowRect(IntPtr h,out R r);
    [DllImport("user32.dll")]static extern bool GetCursorPos(out D.Point p);
    [DllImport("user32.dll")]static extern uint GetWindowThreadProcessId(IntPtr h,out int pid);
    [DllImport("user32.dll")]static extern uint GetDpiForWindow(IntPtr h);
    [DllImport("user32.dll")]static extern bool SetWindowPos(IntPtr h,IntPtr after,int x,int y,int w,int height,uint flags);
    [DllImport("dwmapi.dll")]static extern int DwmGetWindowAttribute(IntPtr h,int a,out R r,int size);
    readonly int pid=Process.GetCurrentProcess().Id;
    readonly string exe=Assembly.GetExecutingAssembly().Location;
    IntPtr host,hwnd,prevFg;
    int hostPid,dx,dy; double dpi=1;
    readonly Dock dock=new Dock();
    ModelTracker tracker;
    InlineControl inline;
    IntPtr StripHandle{get{return ui.Follow?(inline==null?IntPtr.Zero:inline.Handle):hwnd;}}
    bool StripVisible{get{return IsWindowVisible(StripHandle);}}
    int queuedPosition;
    double frameDpi=1;
    IntPtr anchorHost;
    Dock lastAutomation;
    string pendingAnchor,savedAnchor;
    long saveAfter,hostBirth;
    IntPtr cacheHost;
    bool hadSelector,inSettings,inDraft;
    // Remember geometry only within one desktop process and HWND. A prompt
    // can temporarily replace the model selector during an upgrade.
    void RestoreAnchor(){
        cacheHost=host;hostBirth=0;pendingAnchor=savedAnchor=null;hadSelector=false;
        try{
            using(var p=Process.GetProcessById(hostPid))hostBirth=p.StartTime.ToUniversalTime().Ticks;
            if(aligned)return;
            string path=Path.Combine(prefDir,"last-model-position.txt");
            if(!File.Exists(path))return;
            var a=File.ReadAllText(path).Trim().Split(' ').Select(long.Parse).ToArray();
            R r;
            if(a.Length!=12||a[0]!=hostPid||a[1]!=hostBirth||a[2]!=host.ToInt64()||
               a[3]!=GetDpiForWindow(host)||!GetWindowRect(host,out r)||a[4]!=r.Width||a[5]!=r.Height)return;
            if(a[6]<0||a[6]>=a[7]||a[7]>=a[8]||a[8]>=a[9]||a[9]>r.Width||
               a[10]<16*dpi||a[10]>=r.Height||a[7]-a[6]<29*dpi||
               Math.Abs(Dock.LastCenter((int)a[8],dpi,a[11]!=0)-a[7])>1)return;
            dock.Left=r.Left+(int)a[6];dock.LastIcon=r.Left+(int)a[7];dock.Picker=r.Left+(int)a[8];
            dock.ComposerRight=r.Left+(int)a[9];dock.Center=dock.ModelMid=r.Top+(int)a[10];
            dock.Right=dock.LastIcon+(int)Math.Round(14*dpi);dock.NativeRing=a[11]!=0;
            dock.Scale=dpi;aligned=hadSelector=true;
        }catch(Exception){ /* Never trust a partial or stale cache. */ }
    }
    void RememberAnchor(){
        R r;
        if(hostBirth==0||cacheHost!=host||!GetWindowRect(host,out r))return;
        string s=string.Join(" ",hostPid,hostBirth,host.ToInt64(),GetDpiForWindow(host),r.Width,r.Height,
            dock.Left-r.Left,dock.LastIcon-r.Left,dock.Picker-r.Left,dock.ComposerRight-r.Left,
            dock.ModelMid-r.Top,dock.NativeRing?1:0);
        if(s!=pendingAnchor){pendingAnchor=s;saveAfter=timer.ElapsedMilliseconds+650;return;}
        if(s==savedAnchor||timer.ElapsedMilliseconds<saveAfter)return;
        savedAnchor=s;
        try{Directory.CreateDirectory(prefDir);File.WriteAllText(Path.Combine(prefDir,"last-model-position.txt"),s);}
        catch(IOException){}catch(UnauthorizedAccessException){}
    }
    ContextOption contextOption;
    DateTime nextAlign=DateTime.MinValue;
    bool aligned;
    readonly Dock probe=new Dock();
    readonly DockFilter filter=new DockFilter();
    bool launchedWithCodex;
    DateTime exitAfter=DateTime.MaxValue;
    R lastFrame;
    bool standalone,open,dragging,pressed,menuUp,wasActive,shutdown,reading,dirty=true,reload;
    D.Point down;int oldx,oldy,downChip;
    Catalog data;
    readonly System.Collections.Generic.Dictionary<int,DesktopRoutes> desktops=new System.Collections.Generic.Dictionary<int,DesktopRoutes>();
    readonly ConversationPool localPool=new ConversationPool();
    ConversationPool activePool;
    int selectionRevision;
    string appliedRoute;
    DateTime nextData;
    Dashboard ui;
    Window win;
    Forms.ContextMenuStrip menu;
    DispatcherTimer heart;
    DateTime nextPoll=DateTime.MinValue,nextSearch=DateTime.MinValue;
    long minute;
    EventWaitHandle wake;
    static double Clamp(double value,double low,double high){return Math.Max(low,Math.Min(high,value));}
    void LoadSettings(){
        try{
            string[] p=File.ReadAllLines(Path.Combine(prefDir,"position.txt"));
            if(p.Length>=4){ui.Pinned=p[0]=="1";ui.Bottom=p[1]=="1";int.TryParse(p[2],out dx);int.TryParse(p[3],out dy);}
            if(p.Length>=5)ui.Follow=p[4]=="1";
            if(ui.Follow){ui.Bottom=false;dx=dy=0;}
        }catch{}
    }
    void ReadStartupOptions(){
        ui.AutoStart=false;
        try{
            using(var k=Registry.CurrentUser.OpenSubKey(RunKey))ui.AutoStart=k!=null&&Convert.ToString(k.GetValue("CodexPulse")).IndexOf(exe,StringComparison.OrdinalIgnoreCase)>=0;
        }catch{}
        try{ui.StartWithCodex=CodexStartup.Enabled();}catch{ui.StartWithCodex=null;}
    }
    void CodexStartOption(){
        try{
            bool enable=!CodexStartup.Enabled();
            CodexStartup.Configure(enable);
            ui.StartWithCodex=CodexStartup.Enabled();
        }catch(Exception ex){
            ui.StartWithCodex=null;
            MessageBox.Show(win,"无法更新随 Codex 启动设置。"+ex.Message,AppName);
        }
        ui.Render(ui.V);
    }
    void Save(){
        try{Directory.CreateDirectory(prefDir);File.WriteAllLines(Path.Combine(prefDir,"position.txt"),new[]{ui.Pinned?"1":"0",ui.Bottom?"1":"0",dx.ToString(),dy.ToString(),ui.Follow?"1":"0"});}catch{}
    }
    void StartOption(){
        try{
            using(var k=Registry.CurrentUser.CreateSubKey(RunKey)){
                if(ui.AutoStart)k.DeleteValue("CodexPulse",false);else k.SetValue("CodexPulse","\""+exe+"\" --background");
                ui.AutoStart=!ui.AutoStart;ui.Render(ui.V);
            }
        }catch{MessageBox.Show(win,"当前用户无法更改此启动项。",AppName);}
    }
    static int Pid(IntPtr h){int id=0;if(h!=IntPtr.Zero)GetWindowThreadProcessId(h,out id);return id;}
    static bool IsHost(Process process){
        try {
            string name=process.ProcessName.ToLowerInvariant();
            if(name!="chatgpt"&&name!="codex")return false;
            string path=process.MainModule.FileName;
            return path.IndexOf("OpenAI.Codex_",StringComparison.OrdinalIgnoreCase)>=0||
                (name=="codex"&&File.Exists(Path.Combine(Path.GetDirectoryName(path),"resources","app.asar")));
        }catch{return false;}
    }
    void Locate(IntPtr fg) {
        if(host!=IntPtr.Zero&&(!IsWindow(host)||Pid(host)!=hostPid)){host=IntPtr.Zero;hostPid=0;}
        if(fg!=prevFg){
            prevFg=fg;int id=Pid(fg);
            if(id!=pid&&id>0)try{
                using(Process p=Process.GetProcessById(id))if(IsHost(p)&&GetWindow(fg,4)==IntPtr.Zero&&!InputWindow(fg)){
                    R r;if(GetWindowRect(fg,out r)&&r.Width>480&&r.Height>320){host=fg;hostPid=id;standalone=false;}
                }
            }catch{}
        }
        if(host!=IntPtr.Zero||nextSearch>DateTime.UtcNow)return;
        nextSearch=DateTime.UtcNow.AddSeconds(2);
        foreach(string name in new[]{"ChatGPT","Codex"})foreach(var p in Process.GetProcessesByName(name)){
            try{if(host==IntPtr.Zero&&p.MainWindowHandle!=IntPtr.Zero&&IsHost(p)){host=p.MainWindowHandle;hostPid=p.Id;}}catch{}finally{p.Dispose();}
        }
    }
    bool HostVisible(){
        if(host==IntPtr.Zero||!IsWindowVisible(host)||IsIconic(host))return false;
        int cloaked;return DwmGetWindowAttribute(host,14,out cloaked,4)!=0||cloaked==0;
    }
    bool ComposerVisible(){return !inSettings&&(tracker==null||tracker.HasComposer);}
    bool CanShow(){return open||!ui.Follow||(!standalone&&HostVisible()&&ComposerVisible()&&aligned&&ui.Inline);}
    void SettingsPage(bool active){
        if(inSettings==active)return;
        inSettings=active;
        if(!ui.Follow)return;
        ClearHover();filter.Clear();lastAutomation=null;nextAlign=DateTime.MinValue;
        if(active){
            if(inline!=null)inline.Clear();
            if(tracker!=null)tracker.Follow(IntPtr.Zero,0,1,false,false);
        }else Position();
    }
    void ResetAnchor(){
        ClearHover();dock.Reset();probe.Reset();filter.Clear();aligned=false;nextAlign=DateTime.MinValue;
        lastAutomation=null;anchorHost=IntPtr.Zero;cacheHost=IntPtr.Zero;
    }
    // Coalesce updates while WPF is busy. Only the newest reading is applied.
    void PositionChanged(){
        if(Interlocked.Exchange(ref queuedPosition,1)!=0)return;
        win.Dispatcher.BeginInvoke(DispatcherPriority.Render,new Action(delegate{
            Interlocked.Exchange(ref queuedPosition,0);
            if(shutdown||!ui.Follow||standalone||!HostVisible())return;
            PlaceStrip();
        }));
    }
    void PlaceStrip(){
        Position();
        if((open||!ui.Follow)&&!win.IsVisible&&CanShow()){win.Show();Position();}
    }
    int mousePending;
    int ChipAt(D.Point pt){
        R r;
        return GetWindowRect(StripHandle,out r)?HoverState.ChipAt(pt,D.Rectangle.FromLTRB(r.Left,r.Top,r.Right,r.Bottom),ui.Pitch*dpi):0;
    }
    void FinishClick(D.Point pt){
        int start=downChip;downChip=0;R r;
        if(!StripVisible||!GetWindowRect(StripHandle,out r))return;
        int end=HoverState.ChipAt(pt,D.Rectangle.FromLTRB(r.Left,r.Top,r.Right,r.Bottom),ui.Pitch*dpi);
        if(!HoverState.Clicked(start,end,down,pt,dpi))return;
        // A click only skips the initial hover delay, including on an alert.
        pointer.Start();InspectAt(pt,r,start);
    }
    void InlineMouse(IntPtr sender,int msg,D.Point pt,int clickedChip){
        if(msg==0x200&&Interlocked.Exchange(ref mousePending,1)!=0)return;
        win.Dispatcher.BeginInvoke(DispatcherPriority.Input,new Action(delegate{
            if(msg==0x200)Interlocked.Exchange(ref mousePending,0);
            if(shutdown||!ui.Follow||menuUp||sender!=StripHandle||!StripVisible||inSettings)return;
            if(msg==0x202){
                // Embedded icons remain visible beside an expanded dashboard.
                // Keep a pinned dashboard, otherwise return to the basic card.
                if(!HostVisible()||GetAncestor(sender,2)!=host)return;
                if(open&&!ui.Pinned)SetOpen(false,false);
                R r;if(!GetWindowRect(sender,out r))return;
                pointer.Start();InspectAt(pt,r,clickedChip);
                return;
            }
            if(open)return;
            if(msg==0x205){ShowMenu();return;}
            if(!pointer.IsEnabled){pointer.Start();Inspect();}
        }));
    }
    // Look only at the class/owner of a popup, never the composition text.
    static bool InputWindow(IntPtr h){
        if(h==IntPtr.Zero)return false;
        var buffer=new System.Text.StringBuilder(128);
        GetClassName(h,buffer,buffer.Capacity);
        string cls=buffer.ToString().ToLowerInvariant();
        if(cls.StartsWith("sopy_")||cls.Contains("sogou")||cls.Contains("candidate")||cls.Contains("inputmethod")||
            cls.Contains("imeui")||cls.Contains("msctf")||cls=="ime"||cls=="weaselpanel")return true;
        if(cls=="chrome_widgetwin_1")return false;
        try{using(var p=Process.GetProcessById(Pid(h))){
            string n=p.ProcessName.ToLowerInvariant();
            return n=="textinputhost"||n.StartsWith("sogou")||n=="weaselserver"||n=="chsime"||n=="ctfmon";
        }}catch{return false;}
    }
    bool CandidateOverlaps(Dock target){
        int y=target.ModelMid;
        int top=y-(int)(18*dpi),bottom=y+(int)(28*dpi);
        int left=target.Picker-(int)(108*dpi),right=target.Picker+(int)(48*dpi);
        // Hit-test the selector and icons, then check the whole control row
        // for IME windows cutting through the composer's bottom edge.
        {
            int step=Math.Max(6,(int)(12*dpi));
            for(int cy=y-(int)(8*dpi);cy<=y+(int)(9*dpi);cy+=Math.Max(3,(int)(8*dpi))){
                for(int cx=left;cx<=right;cx+=step){
                    var root=GetAncestor(WindowFromPoint(new D.Point(cx,cy)),2);
                    R bounds;
                    if(root!=IntPtr.Zero&&root!=host&&root!=hwnd&&root!=flyHandle&&
                        GetWindowRect(root,out bounds)&&Dock.PopupSize(bounds.Width,bounds.Height,dpi)&&InputWindow(root))return true;
                }
            }
        }
        left=Math.Min(left,target.Left-(int)(114*target.Scale));
        right=Math.Max(right,target.ComposerRight);
        IntPtr h=GetTopWindow(IntPtr.Zero);
        for(int i=0;i<512&&h!=IntPtr.Zero&&h!=host;i++,h=GetWindow(h,2)){
            if(h==hwnd||h==flyHandle||!IsWindowVisible(h)||IsIconic(h))continue;
            R r;if(!GetWindowRect(h,out r)||r.Bottom<=top||r.Top>=bottom||r.Left>=right||r.Right<=left)continue;
            if(!Dock.PopupSize(r.Width,r.Height,dpi))continue;
            int cloaked;if(DwmGetWindowAttribute(h,14,out cloaked,4)==0&&cloaked!=0)continue;
            if(InputWindow(h))return true;
        }
        return false;
    }
    [DllImport("dwmapi.dll")]static extern int DwmGetWindowAttribute(IntPtr h,int a,out int value,int size);
    // The floating Sogou status bar can belong to the foreground application.
    // Match only its window class, never a candidate list or a process name.
    static System.Collections.Generic.IEnumerable<D.Rectangle> StatusBars(){
        IntPtr h=IntPtr.Zero;
        for(int i=0;i<128;i++){
            h=FindWindowEx(IntPtr.Zero,h,"SoPY_Status",null);
            if(h==IntPtr.Zero)yield break;
            R r;int cloaked;
            if(!IsWindowVisible(h)||IsIconic(h)||!GetWindowRect(h,out r)||r.Width<=0||r.Height<=0)continue;
            if(DwmGetWindowAttribute(h,14,out cloaked,4)==0&&cloaked!=0)continue;
            yield return D.Rectangle.FromLTRB(r.Left,r.Top,r.Right,r.Bottom);
        }
    }
    static D.Rectangle ClearStatusBar(D.Rectangle panel,D.Rectangle bar,D.Rectangle screen,double scale,bool scrollable){
        if(!panel.IntersectsWith(bar))return panel;
        int gap=(int)Math.Ceiling(6*scale);
        int below=bar.Bottom+gap,above=bar.Top-gap;
        bool down=below-panel.Top<=panel.Bottom-above;
        bool fitsBelow=below+panel.Height<=screen.Bottom-2,fitsAbove=above-panel.Height>=screen.Top+2;
        if(fitsBelow||fitsAbove){
            panel.Y=fitsBelow&&(down||!fitsAbove)?below:above-panel.Height;
            return panel;
        }
        // Keep the dashboard's outer edge anchored when only a short
        // section is obscured. Its content already scrolls.
        int remain=down?panel.Bottom-below:above-panel.Top;
        if(scrollable&&remain>=Math.Max(450*scale,panel.Height*.75))
            return new D.Rectangle(panel.X,down?below:panel.Top,panel.Width,remain);
        int left=bar.Left-gap-panel.Width,right=bar.Right+gap;
        if(left>=screen.Left+2&&(right+panel.Width>screen.Right-2||panel.X-left<=right-panel.X))panel.X=left;
        else if(right+panel.Width<=screen.Right-2)panel.X=right;
        else if(scrollable&&remain>=300*scale)
            return new D.Rectangle(panel.X,down?below:panel.Top,panel.Width,remain);
        return panel;
    }
    void Position(){
        if(hwnd==IntPtr.Zero)return;
        R r=new R();bool anchored=HostVisible()&&!standalone;
        if(ui.Follow){
            if(!open&&win.IsVisible)win.Hide();
            if(win.Content==ui.Mini)win.Content=null;
        }else{
            if(inline!=null)inline.Clear();
            if(!open&&win.Content!=ui.Mini)win.Content=ui.Mini;
        }
        if((open||!ui.Follow)&&!win.Topmost)win.Topmost=true;
        if(tracker!=null&&(!anchored||inSettings))tracker.Follow(IntPtr.Zero,0,1,false,false);
        D.Rectangle screen=(anchored?Forms.Screen.FromHandle(host):Forms.Screen.FromHandle(hwnd)).WorkingArea;
        if(anchored){
            if(DwmGetWindowAttribute(host,9,out r,16)!=0)GetWindowRect(host,out r);
            r.Left=Math.Max(screen.Left,r.Left);r.Top=Math.Max(screen.Top,r.Top);r.Right=Math.Min(screen.Right,r.Right);r.Bottom=Math.Min(screen.Bottom,r.Bottom);
        }
        if(!anchored||r.Width<150||r.Height<180){r.Left=screen.Left;r.Top=screen.Top;r.Right=screen.Right;r.Bottom=screen.Bottom;}
        dpi=Math.Max(1,GetDpiForWindow(anchored?host:hwnd)/96.0);
        if(tracker!=null&&!ui.Follow&&anchored&&!inSettings)tracker.Follow(host,hostPid,dpi,false,GetForegroundWindow()==host);
        double gap=10*dpi;
        if(!open||ui.Follow){
            if(anchored&&ui.Follow&&!inSettings){
                bool changed=anchorHost!=host||r.Left!=lastFrame.Left||r.Top!=lastFrame.Top||
                    r.Right!=lastFrame.Right||r.Bottom!=lastFrame.Bottom||dpi!=frameDpi;
                if(changed){
                    if(aligned)dock.Reframe(new D.Rectangle(lastFrame.Left,lastFrame.Top,lastFrame.Width,lastFrame.Height),
                        new D.Rectangle(r.Left,r.Top,r.Width,r.Height),dpi/frameDpi);
                    filter.Clear();nextAlign=DateTime.MinValue;
                    lastFrame=r;frameDpi=dpi;anchorHost=host;
                }
                if(cacheHost!=host)RestoreAnchor();
                bool active=GetForegroundWindow()==host;
                bool? usage=contextOption==null?null:contextOption.Read();
                var direct=tracker==null?null:tracker.Follow(host,hostPid,dpi,usage??dock.NativeRing,active);
                if(direct!=null){
                    // Only positions confirmed by the tracker reach the native strip.
                    if(direct!=lastAutomation||!aligned){
                        dock.CopyGeometry(direct);lastAutomation=direct;aligned=true;filter.Clear();
                    }
                    hadSelector=true;RememberAnchor();
                    nextAlign=DateTime.UtcNow.AddMilliseconds(120);
                }else if(ComposerVisible()&&!hadSelector&&active&&contextOption!=null&&DateTime.UtcNow>=nextAlign&&!menuUp&&!pressed){
                    // Only bootstrap from pixels. A prompt or IME can replace
                    // the actual selector with a similar-looking text label.
                    probe.ShowUsage=usage;
                    bool found=probe.Locate(r.Left,r.Top,r.Width,r.Height,dpi,aligned?dock:null);
                    bool blocked=probe.Obscured||(aligned&&CandidateOverlaps(dock))||
                        (found&&(!aligned||probe.UnsafeAfterLayout(dock,dpi))&&CandidateOverlaps(probe));
                    aligned=filter.Observe(dock,probe,found,aligned,blocked,dpi,timer.ElapsedMilliseconds);
                    lastAutomation=null;
                    nextAlign=DateTime.UtcNow.AddMilliseconds(filter.Waiting||blocked?90:240);
                }
            }
            ui.Fit(ui.Follow&&aligned?dock.Available(dpi):0);
            if(ui.Follow&&inline!=null){
                if(anchored&&ComposerVisible()&&aligned&&ui.Inline){
                    int sw=(int)Math.Ceiling((4*ui.Pitch+2)*dpi),sh=2*(int)Math.Round(16*dpi);
                    int sx=dock.StripX(sw,ui.Pitch,dpi);
                    int sy=dock.ModelMid-sh/2;
                    inline.Present(host,hostPid,ui,new D.Rectangle(sx,sy,sw,sh),dpi,shown);
                }else{
                    if(shown>0)ClearHover();
                    inline.Clear();
                }
                if(!open)return;
            }
            if(!CanShow()){
                if(win.IsVisible){ClearHover();win.Hide();}
                return;
            }
        }
        int width,height;
        if(open){
            width=(int)Math.Round(356*dpi);height=(int)Math.Min(Math.Max(r.Height-2*gap,Math.Min(screen.Height-2*gap,450*dpi)),(ui.V==null||ui.V.Quota==null||ui.V.Quota.Values.Count<=1?790:812)*dpi);
        }else{
            ui.Mini.Measure(new Size(double.PositiveInfinity,double.PositiveInfinity));
            width=(int)Math.Ceiling((Math.Ceiling(ui.Mini.DesiredSize.Width)+2)*dpi);
            height=ui.Inline?2*(int)Math.Round(16*dpi):(int)Math.Ceiling(Math.Max(33,Math.Ceiling(ui.Mini.DesiredSize.Height))*dpi);
        }
        double x=r.Right-gap-width,y=r.Bottom-gap-height;
        if(anchored&&screen.Right-r.Right>=width+gap*2) x=r.Right+gap;
        if(!open){
            if(ui.Bottom){
                x=(r.Left+r.Right-width)/2.0;
                if(anchored&&screen.Bottom-r.Bottom>=height+gap)y=r.Bottom+gap/2;
                else y=r.Bottom-height-6*dpi;
            }else if(x<r.Right)y=r.Bottom-height-Math.Min(166*dpi,r.Height*.32);
            if(!ui.Follow){x+=dx*dpi;y+=dy*dpi;}
        }
        int left=(int)Clamp(x,screen.Left+2,screen.Right-width-2),top=(int)Clamp(y,screen.Top+2,screen.Bottom-height-2);
        if(open){
            var panel=new D.Rectangle(left,top,width,height);
            foreach(var bar in StatusBars())panel=ClearStatusBar(panel,bar,screen,dpi,true);
            left=panel.X;top=panel.Y;height=panel.Height;
        }
        R cur;GetWindowRect(hwnd,out cur);
        if(cur.Left!=left||cur.Top!=top||cur.Width!=width||cur.Height!=height)
            SetWindowPos(hwnd,IntPtr.Zero,left,top,width,height,0x14);
    }
    void SetOpen(bool yes,bool focus,int page=0){
        ClearHover();
        if(open&&!yes&&ui.Follow&&aligned) nextAlign=DateTime.UtcNow.AddMilliseconds(330);
        open=yes;pressed=dragging=false;downChip=0;ui.Mini.ReleaseMouseCapture();
        win.Content=open?ui.Full:ui.Follow?null:ui.Mini;
        if(open)ui.Go(page);else ui.Render(ui.V,false);
        win.Title=open?AppName:AppName+" · 状态条";
        PlaceStrip();
        if(focus){wasActive=false;win.Activate();}
    }
    void OpenDashboard(){
        standalone=!HostVisible()||Pid(GetForegroundWindow())!=hostPid;
        open=true;nextPoll=DateTime.MinValue;SetOpen(true,true);
    }
    void ResetLocation(){ui.Follow=false;dx=dy=0;Save();ui.Render(ui.V,open);Position();}
    void InlineMode(){ui.Follow=true;ui.Bottom=false;dx=dy=0;filter.Clear();nextAlign=DateTime.MinValue;Save();ui.Render(ui.V,open);Position();}
    void Tick(){
        if(shutdown)return;
        if(wake.WaitOne(0)){OpenDashboard();return;}
        IntPtr previous=host,fg=GetForegroundWindow();int previousProcess=hostPid;
        R popup;
        if(!open&&StripVisible&&HostVisible()&&fg!=host&&Pid(fg)!=pid&&
            GetWindowRect(fg,out popup)&&Dock.PopupSize(popup.Width,popup.Height,dpi)&&InputWindow(fg)){
            filter.Clear();return;
        }
        Locate(fg);
        if(notice!=null&&notice.IsVisible&&(fg!=host||previous!=host||inSettings||open||timer.ElapsedMilliseconds>=hideNoticeAt))notice.Hide();
        if(launchedWithCodex){
            if(host!=IntPtr.Zero)exitAfter=DateTime.UtcNow.AddSeconds(12);
            else if(!open&&DateTime.UtcNow>exitAfter){Quit();return;}
        }
        if(previous!=host||previousProcess!=hostPid){
            pickerHistory.Reset();
            selectionRevision++;activePool=null;appliedRoute=null;inSettings=inDraft=false;
            // Never reframe the previous window's model coordinates into a
            // different host while its own selector is being acquired.
            ClearHover();ResetAnchor();nextAlign=DateTime.MinValue;
            if(inline!=null)inline.Clear();
            nextPoll=DateTime.MinValue;dirty=true;
            ui.Render(new View{Desktop=hostPid!=0},open);
        }
        int active=Pid(fg);bool mine=active==pid,atHost=host!=IntPtr.Zero&&active==hostPid&&HostVisible();
        if(atHost)standalone=false;
        if(!menuUp&&!pressed){
            if(mine)wasActive=true;
            if(!atHost&&!mine&&!standalone){
                if(!open&&ui.Follow&&HostVisible()){
                    if(shown>0)ClearHover();
                    PlaceStrip();return;
                }
                if(tracker!=null)tracker.Follow(IntPtr.Zero,0,1,false,false);
                if(shown>0||win.IsVisible)ClearHover();
                if(win.IsVisible)win.Hide();return;
            }
            if(!atHost&&!mine&&standalone&&wasActive){
                standalone=false;wasActive=false;ClearHover();win.Hide();return;
            }
            if(atHost&&wasActive&&open&&!ui.Pinned)SetOpen(false,false);
            if(atHost)wasActive=false;
        }
        PlaceStrip();
        if(!open&&!menuUp&&!pressed&&!pointer.IsEnabled&&StripVisible){
            D.Point pt;R rc;if(GetCursorPos(out pt)&&GetWindowRect(StripHandle,out rc)&&pt.X>=rc.Left&&pt.X<rc.Right&&pt.Y>=rc.Top&&pt.Y<rc.Bottom){pointer.Start();Inspect();}
        }
        if(DateTime.UtcNow>=nextPoll&&!reading){
            nextPoll=DateTime.UtcNow.AddMilliseconds(250);
            Refresh();
        }
    }
    async void Refresh(){
        if(reading){dirty=true;return;}
        reading=true;string route=null,previousRoute=appliedRoute;bool force=dirty,all=reload;dirty=reload=false;
        int revision=selectionRevision;ConversationPool pool=null;
        bool settings=inSettings,draft=inDraft;
        int process=hostPid;IntPtr window=host;
        var sample=tracker==null||settings||standalone?null:tracker.Selection(window);
        var choice=sample==null?ModelChoice.Empty:sample.Choice;
        if((inDraft||!string.IsNullOrEmpty(previousRoute))&&sample!=null)pickerHistory.Add(sample);
        var presented=ui.V;
        if(presented!=null&&!presented.Manual&&!presented.Picker.Same(choice))force=true;
        try{
            long now=DateTimeOffset.UtcNow.ToUnixTimeSeconds()/60;
            View v=await Task.Run(delegate(){
                DesktopRoutes routes;
                if(!desktops.TryGetValue(process,out routes))desktops[process]=routes=new DesktopRoutes();
                routes.ForgetClosed(h=>IsWindow(new IntPtr(h))&&Pid(new IntPtr(h))==process);
                route=routes.Read(process,window.ToInt64());
                settings=routes.InSettings(window.ToInt64());
                draft=routes.InDraft(window.ToInt64());
                bool moved=route!=previousRoute||draft!=inDraft;
                bool changed;
                if(!force&&!all&&!moved&&DateTime.UtcNow<nextData){
                    if(settings||!data.RefreshRoute(presented,route))return null;
                    changed=true;
                }else{
                    nextData=DateTime.UtcNow.AddMilliseconds(1500);
                    if(all)data=new Catalog(data.Home);
                    changed=data.Refresh(route);
                }
                // The first catalog scan can outlast a navigation.
                route=routes.Read(process,window.ToInt64());
                settings=routes.InSettings(window.ToInt64());
                draft=routes.InDraft(window.ToInt64());
                pool=route==null?localPool:routes.Pool(window.ToInt64());
                return changed||force||all||route!=previousRoute||draft!=inDraft||now!=minute?data.ForPanel(pool,DateTime.Now,route):null;
            });
            if(shutdown)return;
            if(revision!=selectionRevision||process!=hostPid||window!=host){dirty=true;return;}
            SettingsPage(settings);
            if(v!=null){
                bool navigation=route!=appliedRoute||activePool!=pool||draft!=inDraft;
                // Keep a pressed button (or scrollbar thumb) alive until release.
                if(!navigation&&open&&win.IsMouseCaptureWithin){dirty=true;return;}
                if(navigation){
                    ClearHover();filter.Clear();nextAlign=DateTime.MinValue;
                    // Only a confirmed new-chat composer can carry a sample
                    // across the transition to a newly allocated thread ID.
                    bool first=inDraft&&activePool!=null&&activePool==pool&&!string.IsNullOrEmpty(route);
                    pickerHistory.Navigate(first);
                    if(notice!=null&&notice.IsVisible)notice.Hide();
                }
                activePool=pool;appliedRoute=route;inDraft=draft;
                if(pool!=null&&v.Current!=null&&!v.Manual)pool.Pin(route,"");
                if(!settings&&!v.Manual){
                    if(!navigation)v.Picker=choice;
                    if(v.Current!=null&&v.Current.Id==route)
                        v.Before=pickerHistory.Before(window.ToInt64()+"|"+route,v.Current.Route.Started,v.Current.Turns==1);
                }
                v.Guard=guard.Choice;
                minute=now;ui.Render(v,open);Position();CheckNotice(v);
            }
        }catch{
            if(!shutdown){dirty=true;if(ui.V==null)ui.Render(new View{Errors=1},open);}
        }finally{
            reading=false;
            if(dirty)nextPoll=DateTime.MinValue;
        }
    }
    void Quit(){
        if(shutdown)return;
        shutdown=true;if(foregroundHook!=IntPtr.Zero)UnhookWinEvent(foregroundHook);
        if(tracker!=null)tracker.Dispose();heart.Stop();ClearHover();if(inline!=null)inline.Dispose();
        if(fly!=null)fly.Close();if(notice!=null)notice.Close();if(menu!=null)menu.Dispose();win.Close();Application.Current.Shutdown();
    }
    void ShowMenu(){
        if(menu==null)BuildMenu();
        menu.Show(Forms.Cursor.Position);
    }
    void BuildMenu(){
        menu=new Forms.ContextMenuStrip();menu.Font=new D.Font("Microsoft YaHei UI",9);
        menu.Items.Add("展开 Codex Pulse",null,(s,e)=>OpenDashboard());
        menu.Items.Add("模型路由与子代理",null,(s,e)=>SetOpen(true,true,7));
        menu.Items.Add("收起为状态条",null,(s,e)=>SetOpen(false,false));
        menu.Items.Add("跟随当前对话",null,(s,e)=>ui.Select(""));
        menu.Items.Add(new Forms.ToolStripSeparator());
        menu.Items.Add("紧靠模型栏左侧",null,(s,e)=>{InlineMode();SetOpen(false,false);});
        menu.Items.Add("停靠窗口右侧",null,(s,e)=>{ui.Bottom=false;ResetLocation();SetOpen(false,false);});
        menu.Items.Add("停靠窗口底部",null,(s,e)=>{ui.Bottom=true;ResetLocation();SetOpen(false,false);});
        menu.Items.Add("重新定位",null,(s,e)=>{if(ui.Follow)InlineMode();else ResetLocation();});
        menu.Items.Add(new Forms.ToolStripSeparator());
        menu.Items.Add("退出",null,(s,e)=>Quit());
        menu.Opened+=(s,e)=>{menuUp=true;ClearHover();};menu.Closed+=(s,e)=>menuUp=false;
    }
    IntPtr StripActivation(IntPtr h,int msg,IntPtr w,IntPtr l,ref bool handled){
        // WM_MOUSEACTIVATE: only the movable strip should return MA_NOACTIVATE.
        if(msg==0x21&&!open){handled=true;return new IntPtr(3);}
        return IntPtr.Zero;
    }
    void Bind(){
        HwndSource.FromHwnd(hwnd).AddHook(StripActivation);
        ui.SetGuard=ChangeGuard;
        ui.ReadStartupOptions=ReadStartupOptions;
        ui.Exit=Quit;ui.Collapse=()=>SetOpen(false,false);
        ui.TogglePin=()=>{ui.Pinned=!ui.Pinned;Save();ui.Render(ui.V);};
        ui.SwitchMode=()=>{ui.Bottom=!ui.Bottom;ResetLocation();};
        ui.SwitchStart=StartOption;ui.SwitchCodexStart=CodexStartOption;ui.Reset=ResetLocation;ui.SelectInline=InlineMode;
        ui.Rescan=()=>{dirty=true;reload=true;Refresh();};
        ui.Select=id=>{
            if(activePool!=null)activePool.Pin(appliedRoute,id);
            selectionRevision++;dirty=true;Refresh();
        };
        win.KeyDown+=(s,e)=>{if(e.Key==Key.Escape){if(ui.Page==0)ui.Collapse();else ui.Go(0);e.Handled=true;}};
        win.Closing+=(s,e)=>{if(!shutdown){e.Cancel=true;ui.Collapse();}};
        ui.Mini.MouseRightButtonUp+=(s,e)=>{e.Handled=true;ShowMenu();};
        ui.Mini.MouseLeftButtonDown+=(s,e)=>{
            GetCursorPos(out down);downChip=ChipAt(down);oldx=dx;oldy=dy;pressed=true;dragging=false;ui.Mini.CaptureMouse();e.Handled=true;
        };
        ui.Mini.MouseMove+=(s,e)=>{
            if(!pressed||e.LeftButton!=MouseButtonState.Pressed||ui.Inline)return;
            D.Point pt;GetCursorPos(out pt);int x=pt.X-down.X,y=pt.Y-down.Y;
            if(!dragging&&Math.Abs(x)+Math.Abs(y)<4*dpi)return;
            if(ui.Follow){ui.Follow=false;ui.Bottom=false;oldx=oldy=0;}
            dragging=true;ClearHover();dx=oldx+(int)Math.Round(x/dpi);dy=oldy+(int)Math.Round(y/dpi);Position();
        };
        ui.Mini.MouseLeftButtonUp+=(s,e)=>{
            if(!pressed)return;pressed=false;ui.Mini.ReleaseMouseCapture();e.Handled=true;
            if(dragging){dragging=false;downChip=0;Save();}
            else{D.Point pt;if(GetCursorPos(out pt))FinishClick(pt);}
        };
        ui.Mini.LostMouseCapture+=(s,e)=>{pressed=false;};
        ui.Mini.KeyDown+=(s,e)=>{
            if(e.Key!=Key.Enter&&e.Key!=Key.Space)return;
            e.Handled=true;
            D.Point pt;R r;
            if(!open&&StripVisible&&GetCursorPos(out pt)&&GetWindowRect(StripHandle,out r)){
                int chip=ChipAt(pt);
                if(chip>0){pointer.Start();InspectAt(pt,r,chip);}
            }
        };
    }
    public void Run(EventWaitHandle signal,bool background){
        wake=signal;
        string home=Environment.GetEnvironmentVariable("CODEX_HOME");
        if(string.IsNullOrEmpty(home)||!Directory.Exists(home))home=Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile),".codex");
        data=new Catalog(home);contextOption=new ContextOption(home);ui=new Dashboard();LoadSettings();LoadGuard();ui.Render(null,false);
        win=new Window{Title=AppName,WindowStyle=WindowStyle.None,ShowInTaskbar=false,AllowsTransparency=true,Background=Brushes.Transparent,
            ResizeMode=ResizeMode.NoResize,ShowActivated=false,Topmost=!ui.Follow,Width=356,Height=500,SizeToContent=SizeToContent.Manual,WindowStartupLocation=WindowStartupLocation.Manual};
        hwnd=new WindowInteropHelper(win).EnsureHandle();
        inline=new InlineControl(InlineMouse);
        tracker=new ModelTracker(PositionChanged);
        // Out-of-context EVENT_SYSTEM_FOREGROUND only. No keyboard hooks.
        foregroundEvent=delegate{
            if(!shutdown&&ui.Follow){
                tracker.Wake();
                win.Dispatcher.BeginInvoke(DispatcherPriority.Input,new Action(Tick));
            }
        };
        foregroundHook=SetWinEventHook(3,3,IntPtr.Zero,foregroundEvent,0,0,0);
        InitHover();Bind();
        IntPtr fg=GetForegroundWindow();Locate(fg);
        open=false;win.Content=ui.Follow?null:ui.Mini;
        win.Title=AppName+" · 状态条";
        if(!background)OpenDashboard();
        heart=new DispatcherTimer(DispatcherPriority.Background){Interval=TimeSpan.FromMilliseconds(185)};
        heart.Tick+=(s,e)=>Tick();heart.Start();Refresh();
    }
    [STAThread] public static void Main(string[] args){
        if(args.Length==1&&(args[0]=="--bind-codex"||args[0]=="--unbind-codex"||args[0]=="--check-codex")){
            try{
                bool desired=args[0]!="--unbind-codex";
                if(args[0]!="--check-codex")CodexStartup.Configure(desired);
                Environment.ExitCode=CodexStartup.Enabled()==desired?0:1;
            }catch(Exception ex){Environment.ExitCode=ex.HResult;}
            return;
        }
        bool first;
        using(var m=new Mutex(true,@"Local\CodexPulse_Dashboard_v1",out first))
        using(var signal=new EventWaitHandle(false,EventResetMode.AutoReset,@"Local\CodexPulse_Open_v1")){
            bool bg=args.Contains("--tray")||args.Contains("--background")||args.Contains("--with-codex");
            if(!first){if(!bg)signal.Set();return;}
            try{
                // Limit this policy to Pulse. The host keeps its own renderer.
                RenderOptions.ProcessRenderMode=RenderMode.SoftwareOnly;
                var app=new Application{ShutdownMode=ShutdownMode.OnExplicitShutdown};
                var instance=new Companion{launchedWithCodex=args.Contains("--with-codex"),exitAfter=DateTime.UtcNow.AddSeconds(90)};
                instance.Run(signal,bg);
                app.Run();
                GC.KeepAlive(instance);
            }catch(Exception e){if(!bg)MessageBox.Show("面板未能正常打开。\n"+e.Message,AppName,MessageBoxButton.OK,MessageBoxImage.Information);else Environment.ExitCode=1;}
            finally{m.ReleaseMutex();}
        }
    }
}
}

