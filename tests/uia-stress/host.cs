using System;
using System.Diagnostics;
using System.IO;
using System.Threading;
using System.Windows;
using System.Windows.Automation.Peers;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Interop;
using System.Windows.Threading;
using System.Runtime.InteropServices;

class Node : Canvas {
    public static bool Slow;
    public static int TypeReads;
    public string Token, Label="";
    public AutomationControlType Role;
    class Peer : FrameworkElementAutomationPeer {
        public Peer(Node n) : base(n) {}
        protected override string GetClassNameCore(){
            // A slow ancestor lookup must not repeatedly invalidate
            // the complete toolbar when the other one stays compact.
            var node=(Node)Owner;
            if(Slow && node.Role==AutomationControlType.Group)Thread.Sleep(86);
            return node.Token;
        }
        protected override AutomationControlType GetAutomationControlTypeCore(){++TypeReads;return ((Node)Owner).Role;}
        protected override bool IsOffscreenCore(){return !((Node)Owner).IsVisible;}
        protected override bool IsControlElementCore(){return true;}
        protected override string GetNameCore(){return ((Node)Owner).Label;}
    }
    protected override AutomationPeer OnCreateAutomationPeer(){return new Peer(this);}
    public Node Add(string key,AutomationControlType role) {
        var n=new Node{Token=key,Role=role,Focusable=false,IsHitTestVisible=false};
        Children.Add(n);return n;
    }
    public void Set(double x,double y,double w,double h) {
        Canvas.SetLeft(this,x);Canvas.SetTop(this,y);Width=w;Height=h;
    }
    public string Coords() {
        if(!IsVisible)return "0 0 0 0";
        var a=PointToScreen(new Point());
        var b=PointToScreen(new Point(ActualWidth,ActualHeight));
        return Math.Round(a.X)+" "+Math.Round(a.Y)+" "+Math.Round(b.X)+" "+Math.Round(b.Y);
    }
}
class Column {
    public Node shell,body,edit,access,picker,neighbor;
    public Column(Node root,bool right) {
        shell=root.Add(right?"thread-tab-controls qa":"thread-main-controls qa",AutomationControlType.Group);
        body=shell.Add("ComposerLayoutBody-qa",AutomationControlType.Group);
        edit=body.Add("ProseMirror",AutomationControlType.Edit);
        access=body.Add("h-token-button-composer",AutomationControlType.Button);
        picker=body.Add("h-token-button-composer /composer-control:",AutomationControlType.Button);
    }
    public void Configure(int mode,double x,double bottom,double width,double scale,int label) {
        bool small=mode==2||mode==3, noPicker=mode==2||mode==4;
        double height=small?44:98;
        shell.Set(x,bottom-height*scale,width,height*scale);body.Set(0,0,width,height*scale);
        edit.Set(12*scale,(small?4:14)*scale,width-24*scale,(small?36:40)*scale);
        picker.Set(width-222*scale,(small?8:62)*scale,140*scale,28*scale);
        access.Set(36*scale,(small?8:62)*scale,28*scale,28*scale);
        access.Visibility=(noPicker||mode==5)?Visibility.Collapsed:Visibility.Visible;
        picker.Visibility=noPicker?Visibility.Collapsed:Visibility.Visible;
        picker.Label=label==2?"GPT-6.2 Sol Max":"GPT-6.3 Astra Max";
        access.Label="Access";
        // Keep both original nodes alive. A new button occupies the old
        // ring target without any change to the picker or the composer.
        if((mode==6||mode==7||mode==8)&&neighbor==null){
            neighbor=body.Add("h-token-button-composer",AutomationControlType.Button);
            neighbor.Label="Additional control";
        }
        if(neighbor!=null){
            double gap=mode==7?24:14;
            neighbor.Set(68*scale,(mode==8?66:62)*scale,Math.Max(0,width-(290+gap)*scale),(mode==8?20:28)*scale);
            neighbor.Visibility=mode>=6?Visibility.Visible:Visibility.Collapsed;
        }
    }
    public static string Snapshot(Column c) {
        return c==null?"0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0":
            c.body.Coords()+" "+c.edit.Coords()+" "+c.picker.Coords()+" "+(c.neighbor!=null&&c.neighbor.IsVisible?c.neighbor:c.access).Coords();
    }
}
class Host {
    [DllImport("user32.dll")] static extern int GetWindowLong(IntPtr h,int i);
    [DllImport("user32.dll")] static extern int SetWindowLong(IntPtr h,int i,int v);
    [DllImport("user32.dll",CharSet=CharSet.Unicode)] static extern bool SetProp(IntPtr h,string n,IntPtr v);
    [DllImport("user32.dll",CharSet=CharSet.Unicode)] static extern IntPtr RemoveProp(IntPtr h,string n);
    static Node root;
    static Window window;
    static Process child;
    static Column left,right,ghost;
    static StreamWriter log;
    static int fails,passed,bursts;
    static bool quick,motion,loaded;
    static int frames,misses,acquired,wrongMain,frozenFailures;
    static DispatcherTimer guard;
    static void Prepare(ref Column c,bool isRight,int state,bool rebuild) {
        if((state==0||rebuild)&&c!=null){root.Children.Remove(c.shell);c=null;}
        if(state>0&&c==null)c=new Column(root,isRight);
    }
    // Mode 0 = absent, 1 = full, 2 = compact, 3 = compact with retained picker,
    // 4 = tall editor with neither button, 5 = picker without access sibling.
    // 6 = added neighbor with 14 DIP left, 7 = 24 DIP left, 8 = shorter icon, same centre.
    static void Step(string name,int L,int R,int mask,int lw=716,int rw=368,int dy=0,int dx=0,
                     double zoom=1,int model=1,int rmodel=1,bool native=false,bool active=true,
                     int rebuild=0,int hold=310,int limit=3500,int burst=0,bool duplicateTab=false,bool wake=false,
                     int hostX=16,int hostWidth=1280,bool frozen=false) {
        string command=null;
        window.Dispatcher.Invoke(new Action(delegate {
            guard.Stop();guard.Start();
            if(window.Left!=hostX)window.Left=hostX;
            if(window.Width!=hostWidth)window.Width=hostWidth;
            Prepare(ref ghost,true,duplicateTab?1:0,true);
            if(ghost!=null)ghost.Configure(1,386,265,350,1,2);
            Prepare(ref right,true,R,(rebuild&2)!=0);
            Prepare(ref left,false,L,(rebuild&1)!=0);
            if(right!=null)right.Configure(R,750+dx,265+dy,rw,zoom,rmodel);
            if(left!=null)left.Configure(L,4,265,lw,zoom,model);
            root.UpdateLayout();
            int expectedLabel=L==0||L==2||L==4?0:model;
            command=name+" "+mask+" "+expectedLabel+" "+(native?1:0)+" "+(active?1:0)+" "+hold+" "+
                  (burst>0?burst:limit)+" "+burst+" "+Column.Snapshot(left)+" "+Column.Snapshot(right)+" "+Column.Snapshot(ghost)+" "+(wake?1:0);
            if(frozen){
                // Hold just this synthetic provider. The reader must project
                // the last complete sample without another UIA response.
                child.StandardInput.WriteLine(command);child.StandardInput.Flush();
                Thread.Sleep(190);
            }
        }));
        int reads=Node.TypeReads;
        var elapsed=Stopwatch.StartNew();
        if(!frozen){child.StandardInput.WriteLine(command);child.StandardInput.Flush();}
        string row=child.StandardOutput.ReadLine();
        if(row==null)throw new Exception("probe terminated early at "+name);
        if(loaded)Console.WriteLine("provider {0} type_reads={1} elapsed_ms={2}",
                                    name,Node.TypeReads-reads,elapsed.ElapsedMilliseconds);
        log.WriteLine(row+"\t"+command);log.Flush();
        var fields=row.Split('\t');
        if(fields[1]=="FAIL")++fails;else if(fields[1]=="PASS")++passed;else ++bursts;
        if(motion&&burst>0){
            frames+=int.Parse(fields[9]);
            misses+=int.Parse(fields[10]);
            if(int.Parse(fields[5])>=0)++acquired;
            wrongMain+=int.Parse(fields[11]);
            if(frozen){
                Console.WriteLine("frozen {0} first={1} misses={2}/{3}",name,fields[5],fields[10],fields[9]);
                if(int.Parse(fields[5])<0)++frozenFailures;
            }
        }
        if(burst==0)Console.WriteLine("{0} {1} expected={2} actual={3} stable_ms={4} faults={5} timeline={6}",
            fields[1],name,mask,fields[3],fields[6],fields[4],fields[14]);
    }
    static void Loaded(){
        // Cross both the ordinary editor probes and the longer periodic scan.
        Step("load",1,0,1,hold:650,limit:4500);
        Step("main_long",1,0,1,hold:7800,limit:9700);
        Step("right_join",1,1,3,hold:420);
        Step("right_long",1,1,3,hold:7800,limit:9700);
        Step("right_close",1,0,1,hold:680);
        Step("main_short",1,0,1,hold:3450,limit:4500);
        Step("right_again",1,1,3,hold:420);
        Step("right_removed",1,0,1,hold:320);
        Step("background",1,0,1,hold:4700,limit:5800,active:false);
        Step("bgjoin",1,1,3,hold:440,active:false);
        Step("bgclose",1,0,1,hold:440,active:false);
        Step("fgjoin",1,1,3,hold:440,active:true);
        Step("fgclose",1,0,1,hold:800,active:true);
        Step("join_again",1,1,3,hold:440,active:true);
    }
    static void Motion(){
        Step("motion_initial",1,1,3,hold:650);
        Step("neighbor_added",1,6,1);
        Step("neighbor_shrinks",1,7,3);
        Step("neighbor_grows",1,6,1);
        Step("neighbor_removed",1,1,3);
        Step("short_neighbor",1,8,1);
        Step("short_neighbor_removed",1,1,3);
        Step("left_neighbor",6,1,2);
        Step("left_neighbor_removed",1,1,3);
        Step("window_moves",1,1,3,hostX:86,burst:100,frozen:true);
        Step("window_moved",1,1,3,hostX:86);
        Step("window_returns",1,1,3,burst:100,frozen:true);
        Step("window_returned",1,1,3);
        Step("host_widens",1,1,3,hostWidth:1330,dx:50);
        Step("host_restores",1,1,3);
        Step("overlapping_tabs",1,1,1,duplicateTab:true);
        Step("one_tab_restored",1,1,3);
        // Compare the same main and side width changes with both composers
        // bound. Name every step so TSV output can be compared across builds.
        foreach(string kind in new[]{"main_width","right_vertical","right_width","right_drag"}){
            Step(kind+"_base",1,1,3);
            frames=misses=acquired=0;
            for(int k=0;k<20;k++){
                int alternate=(k+1)%2;
                int dx=kind=="right_drag"?(k<10?k:19-k)*12:0;
                Step(kind+"_"+k,1,1,3,
                     lw:716-(kind=="main_width"?56*alternate:0),
                     rw:368-(kind=="right_width"?56*alternate:0),
                     dy:kind=="right_vertical"?36*alternate:0,
                     dx:dx,burst:kind=="right_drag"?32:72);
            }
            // Short steps deliberately outpace slower UIA providers. Measure
            // them, but require correct recovery instead of a timing cutoff.
            Console.WriteLine("motion {0} acquired_steps={1}/20 mismatched_samples={2}/{3}",
                              kind,acquired,misses,frames);
            Step(kind+"_settled",1,1,3,hold:500);
        }
        if(wrongMain!=0)throw new Exception("Side picker selected as main in motion replay");
    }
    static void Latency() {
        // The host never activates. Only the bool passed to Follow() changes.
        Step("cold_background_main",1,0,1,active:false,hold:550);
        Step("foreground_adds_right",1,1,3,active:true,limit:7700);
        Step("background_closes_right",1,0,1,active:false,hold:800);
        Step("foreground_adds_right_wake",1,1,3,active:true,wake:true,limit:7700);
        Step("foreground_closes_right",1,0,1,active:true,hold:650);
        Step("foreground_adds_right_wake_again",1,1,3,active:true,wake:true,limit:4200);
        Step("foreground_wider_main",1,0,1,lw:1100,active:true,hold:650);
        Step("foreground_split_shrinks_main",1,1,3,active:true,wake:true,limit:4200);
        Step("reset_tab_only",0,1,0,hold:650);
        for(int k=1;k<=3;++k) {
            Step("duplicate_"+k,0,1,0,duplicateTab:true,hold:650,limit:1350,rebuild:2);
            Step("post_duplicate_"+k,0,1,0,hold:500,rebuild:2);
        }
    }
    static void Edges() {
        Step("initial",1,1,3,hold:500);
        foreach(int shift in new[]{97,98,99,-97,-98,-99}){
            Step("offset_"+shift,1,1,3,dy:shift,rebuild:3,limit:1600,hold:500);
        }
        Step("compact_partial",2,1,2,dy:-43,rebuild:3,limit:1600);
        Step("compact_touch",2,1,2,dy:-44,rebuild:3,limit:1600);
        Step("compact_separate",2,1,2,dy:-45,rebuild:3,limit:1600);
        Step("before_move",1,1,3,rebuild:3,hold:550);
        Step("move_without_rebuilding",1,1,3,dy:120,hold:3200,limit:3850);
        Step("one_tab_no_main",0,1,0,rebuild:2,hold:500);
        Step("two_tabs_no_main",0,1,0,rebuild:2,hold:750,limit:2000,duplicateTab:true);
        Step("one_tab_after_duplicate",0,1,0,hold:650);
        Step("main_after_duplicate",1,1,3,hold:650);
        PartialControls();
    }
    static void PartialControls() {
        Step("right_long_compact",1,2,1,hold:2850,limit:4650);
        Step("right_long_recovery",1,1,3);
        Step("left_long_compact",2,1,2,hold:2850,limit:4650);
        Step("left_long_recovery",1,1,3);
        Step("left_tall_no_picker",4,1,2,hold:2850,limit:4650);
        Step("same_height_left_recovery",1,1,3);
        Step("right_tall_no_picker",1,4,1,hold:2850,limit:4650);
        Step("same_height_right_recovery",1,1,3);
    }
    static void Suite(int loops) {
        Step("right_first_tab_only",0,1,0,hold:600);
        Step("same_name_right_first",1,1,3);
        Step("right_lower_overlap",1,1,3,dy:24);
        Step("right_lower_disjoint",1,1,3,dy:120,rebuild:3,limit:3100);
        Step("right_upper_disjoint",1,1,3,dy:-120,rebuild:3,limit:3100);
        Step("restore_pair",1,1,3,rebuild:3);
        Step("left_empty_tab_present",0,1,0,hold:450);
        Step("left_returns",1,1,3);
        Step("left_compact",2,1,2);
        Step("left_recovers",1,1,3);
        Step("right_compact",1,2,1);
        Step("right_recovers",1,1,3);
        Step("right_closed_keep_width",1,0,1);
        Step("right_opens_keep_width",1,1,3);
        if(quick)return;
        Step("main_only_expand",1,0,1,lw:1100);
        Step("open_split_shrink",1,1,3);
        Step("right_moves_only",1,1,3,dy:37,dx:65);
        Step("left_inline_keeps_button",3,1,2);
        Step("left_restores_same_button",1,1,3);
        Step("right_inline_keeps_button",1,3,1);
        Step("right_restores_same_button",1,1,3);
        Step("both_compact",2,2,0);
        Step("right_returns_first",2,1,2);
        Step("left_returns_next",1,1,3);
        Step("left_only_compact",2,0,0);
        Step("left_only_recover",1,0,1);
        Step("pair_reset",1,1,3,rebuild:3);
        Step("different_models",1,1,3,rmodel:2);
        Step("swap_models",1,1,3,model:2);
        Step("same_model_sol",1,1,3,model:2,rmodel:2);
        Step("sidebar_right_to_left_order",1,1,3,rebuild:2);
        Step("right_narrow",1,1,1,rw:294);
        Step("right_wide",1,1,3,rw:430);
        Step("left_narrow",1,1,2,lw:300);
        Step("left_wide",1,1,3);
        Step("native_on",1,1,3,native:true);
        Step("native_narrow",1,1,1,rw:316,native:true);
        Step("native_wide",1,1,3,rw:420,native:true);
        Step("zoom_80",1,1,3,zoom:.8);
        Step("zoom_125",1,1,3,rw:440,zoom:1.25);
        Step("zoom_150",1,1,3,rw:500,zoom:1.5);
        Step("zoom_restore",1,1,3);
        Step("right_access_disappears",1,5,1);
        Step("right_access_restored",1,1,3);
        Step("both_absent",0,0,0,hold:550);
        Step("cold_main_only",1,0,1);
        Step("background_open_right",1,1,3,active:false,limit:7500);
        Step("background_close_right",1,0,1,active:false,limit:7500);
        Step("background_reopen_right",1,1,3,active:false,limit:7600);
        Step("foreground_restore",1,1,3);
        for(int i=1;i<=loops;++i){
            string p="loop"+i+"_";
            Step(p+"gap",0,1,0,rmodel:2,hold:240);
            Step(p+"rebuild",1,1,3,rebuild:3,hold:240);
            Step(p+"compact",2,1,2,hold:240);
            Step(p+"recover",1,1,3,hold:240);
            for(int k=0;k<21;++k) {
                int[] l={1,2,1,0,1,1,3},r={0,1,1,1,2,1,1},m={1,2,3,0,1,3,2};
                int j=k%7;
                Step(p+"fast"+k,l[j],r[j],m[j],lw:j==0?1100:700,dy:(k%4)*9,
                     model:k%2+1,rmodel:2-k%2,rebuild:k%4,burst:38+(k%3)*13);
            }
            Step(p+"fast_final",1,1,3,model:2,rmodel:1,rebuild:3,hold:700);
            Step(p+"drop_side",1,0,1,lw:1120,hold:240);
            Step(p+"add_side",1,1,3,hold:240);
        }
    }
    [STAThread] public static int Main(string[] args) {
        if(args.Length!=2)return 10;
        quick=args[0]=="quick";motion=args[0]=="motion";loaded=args[0]=="loaded";
        Node.Slow=args[0]=="slow";
        bool edges=args[0]=="edges", latency=args[0]=="latency";
        int loops=0;
        if((!quick&&!motion&&!loaded&&!edges&&!latency&&!Node.Slow&&args[0]!="full")||
           !int.TryParse(args[1],out loops)||loops<1||loops==int.MaxValue) {
            Console.Error.WriteLine("Usage: host.exe quick|full|edges|latency|slow|motion|loaded positive-loop-count");return 10;
        }
        string here=AppDomain.CurrentDomain.BaseDirectory;
        string output=Path.Combine(here,"..",args[0]+".tsv");
        root=new Node{Token="@container/app-shell-main-content",Role=AutomationControlType.Group};
        if(loaded)for(int i=0;i<130;++i){
            var group=root.Add("history"+i,AutomationControlType.Group);
            group.Set(0,0,1,1);
            group.Add("title",AutomationControlType.Text).Set(0,0,1,1);
            group.Add("button",AutomationControlType.Button).Set(0,0,1,1);
        }
        window=new Window{Content=root,Title="Pulse synthetic UIA test",Width=1280,Height=405,Left=16,Top=40,
          ShowActivated=false,ShowInTaskbar=false,IsHitTestVisible=false,Focusable=false,
          AllowsTransparency=true,WindowStyle=WindowStyle.None,Opacity=0,Background=Brushes.Transparent};
        var hwnd=new WindowInteropHelper(window).EnsureHandle();
        SetWindowLong(hwnd,-20,GetWindowLong(hwnd,-20)|0x8000020);
        int nonce=new Random().Next(1,Int32.MaxValue);
        if(!SetProp(hwnd,"PulseSyntheticWorkerTest",(IntPtr)nonce))return 11;
        window.Show();
        if(window.IsActive) {window.Close();return 12;}
        var si=new ProcessStartInfo(Path.Combine(here,"probe.exe"),hwnd.ToInt64()+" "+Process.GetCurrentProcess().Id+" "+nonce){
            UseShellExecute=false,CreateNoWindow=true,RedirectStandardOutput=true,RedirectStandardInput=true,WorkingDirectory=here};
        child=Process.Start(si);
        int exit=0;
        log=new StreamWriter(output,false,System.Text.Encoding.UTF8);
        log.WriteLine("stage\tstatus\twant\tgot\tfaults\tfirst_ms\tstable_ms\tlast_bad_ms\telapsed_ms\tsamples\tmiss\twrong_primary\twrong_last_ms\tdpi\ttimeline\tfinal\tlast_mismatch\tinput");
        guard=new DispatcherTimer{Interval=TimeSpan.FromSeconds(25)};
        guard.Tick+=delegate {guard.Stop();if(!child.HasExited)child.Kill();};
        guard.Start();
        ThreadPool.QueueUserWorkItem(delegate {
            try {
                if(Node.Slow){Step("initial",1,1,3,hold:500);PartialControls();}
                else if(loaded)Loaded();
                else if(motion)Motion();else if(edges)Edges();else if(latency)Latency();else Suite(loops);
                child.StandardInput.Close();
                if(!child.WaitForExit(4000)){child.Kill();throw new Exception("probe did not stop");}
                if(child.ExitCode!=0)throw new Exception("probe exit "+child.ExitCode);
                long checks=motion?23:(quick||loaded)?14:edges?24:latency?15:Node.Slow?9:50+7L*loops;
                long transitions=motion?82:quick||loaded||edges||latency||Node.Slow?0:21L*loops;
                if(passed+fails!=checks||bursts!=transitions)throw new Exception("Incomplete suite");
                Console.WriteLine("Summary PASS={0} FAIL={1} BURST={2}",passed,fails,bursts);
                if(frozenFailures!=0)Console.WriteLine("FAIL frozen parent tracking {0}",frozenFailures);
                exit=fails==0&&frozenFailures==0?0:2;
            } catch(Exception e) {Console.Error.WriteLine(e);exit=3;}
            finally {
                log.Dispose();
                if(!child.HasExited)child.Kill();
                window.Dispatcher.BeginInvoke(new Action(delegate{
                    guard.Stop();RemoveProp(hwnd,"PulseSyntheticWorkerTest");window.Close();Dispatcher.ExitAllFrames();
                }));
            }
        });
        Dispatcher.Run();return exit;
    }
}
