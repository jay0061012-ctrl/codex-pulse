#if DOCKTEST
using System;
using System.Drawing;
using System.IO;
namespace Pulse {
internal partial class Dock {internal void LoadFixture(Bitmap b){w=b.Width;h=b.Height;pixels=new int[w*h]; var d=b.LockBits(new Rectangle(0,0,w,h),System.Drawing.Imaging.ImageLockMode.ReadOnly,System.Drawing.Imaging.PixelFormat.Format32bppArgb); try{System.Runtime.InteropServices.Marshal.Copy(d.Scan0,pixels,0,w*h);} finally{b.UnlockBits(d);}}} class DockTest {
  static void Toggle(int modelWidth,double scale){
    int w=(int)(740*scale),h=(int)(132*scale),y=(int)(90*scale),picker=(int)((715-modelWidth)*scale);
    var d=new Dock();
    bool previous=false;
    for(int pass=0;pass<8;pass++){
        bool native=(pass==1||pass==2||pass==4||pass==6);
        using(var bm=new Bitmap(w,h)){
            using(var g=Graphics.FromImage(bm)){
                g.Clear(Color.FromArgb(52,52,53));
                for(int i=0;i<modelWidth-76;i+=6)g.FillRectangle(Brushes.White,picker+(int)(i*scale),y-(int)(4*scale),Math.Max(2,(int)(3*scale)),(int)(9*scale));
                g.SmoothingMode=System.Drawing.Drawing2D.SmoothingMode.AntiAlias;
                if(native)using(var pn=new Pen(Color.FromArgb(68,68,70),(float)(scale*2)))g.DrawEllipse(pn,(float)(picker-26*scale),(float)(y-5*scale),(float)(scale*10),(float)(scale*10));
                int offset=previous?48:15;
                using(var pn=new Pen(Color.FromArgb(155,157,162),(float)(scale*2)))g.DrawEllipse(pn,(float)(picker-(offset+5)*scale),(float)(y-5*scale),(float)(scale*10),(float)(scale*10));
            }
            d.LoadFixture(bm);
            int label=d.PickerEdge((int)(715*scale),40,y,52,scale);
            int ring=d.RingCenter(label,y,52,scale);
            if(Math.Abs(label-picker)>3||((ring!=0)!=native)){Console.WriteLine("toggle mismatch scale="+scale+" width="+modelWidth+" pass="+pass+" expected="+native+" label="+label+" model="+picker+" ring="+ring);Environment.Exit(2);}
        }
        previous=native;
    }
  }
  static void Stable(double scale){
    var filter=new DockFilter();var live=new Dock();
    Func<int,Dock> layout=x=>new Dock{Left=100,Picker=x,LastIcon=Dock.LastCenter(x,scale,false),
        ComposerRight=x+(int)(180*scale),ModelMid=(int)(330*scale),Scale=scale};
    int full=(int)(740*scale),narrow=(int)(435*scale);
    var current=layout(full);var pane=layout(narrow);
    if(filter.Update(live,current,false,false,scale,0)||!filter.Update(live,current,false,false,scale,185))throw new Exception("first lock");
    long t=200;
    for(int i=0;i<10;i++){
        var step=layout(full-(int)(30*i*scale));
        if(!filter.Update(live,step,true,false,scale,t+=185)||live.Picker!=full)throw new Exception("pane animation moved strip");
    }
    filter.Update(live,pane,true,false,scale,t+=185);
    filter.Update(live,pane,true,false,scale,t+=185);
    if(live.Picker!=narrow)throw new Exception("pane never settled");
    for(int i=0;i<50;i++){
        var p=layout(narrow+i%3-1);p.ModelMid+=i%3-1;
        if(!filter.Update(live,p,true,false,scale,t+=370)||live.Picker!=narrow||live.ModelMid!=pane.ModelMid)throw new Exception("jitter");
        if(!filter.Update(live,current,true,true,scale,t+=370)||!filter.Update(live,null,true,true,scale,t+=370)||live.Picker!=narrow)throw new Exception("candidate overlay");
    }
    for(int i=0;i<4;i++)if(!filter.Update(live,null,true,false,scale,t+=370))throw new Exception("brief occlusion");
    filter.Update(live,current,true,false,scale,t+=185);
    if(live.Picker!=narrow)throw new Exception("one-frame false positive");
    filter.Update(live,current,true,false,scale,t+=185);
    if(live.Picker!=full)throw new Exception("closing file pane");
    filter.Update(live,null,true,false,scale,t+=185);
    if(!filter.Update(live,null,true,false,scale,t+=60000)||live.Picker!=full)throw new Exception("timed out a valid anchor");
  }
  static void Typing(double scale){
    // Feed the same combined geometry + occlusion decision as the live window.
    Func<int,Dock> layout=offset=>new Dock{
        Picker=(int)(550*scale)+offset,LastIcon=Dock.LastCenter((int)(550*scale)+offset,scale,false),
        Left=(int)(140*scale)+offset,MeasuredLeft=(int)(140*scale)+offset,
        ComposerRight=(int)(765*scale)+offset,MeasuredRight=(int)(765*scale)+offset,
        Scale=scale,ModelMid=(int)(342*scale),Center=(int)(341*scale)};
    var gate=new DockFilter();var live=layout(0);var good=layout(0);
    long t=0;
    for(int i=0;i<240;i++){
        var cut=layout(0);
        cut.MeasuredRight=cut.ComposerRight-=(int)((120+i%100)*scale);
        cut.Picker-=(int)(98*scale);cut.LastIcon-=(int)(98*scale);
        cut.Obscured=i%3==0;
        // Alternate pixel evidence, IME windows and occasional missing signals.
        if(!gate.Observe(live,cut,i%2==0,true,i%3==1,scale,t+=185)||
            live.Picker!=good.Picker||live.ModelMid!=good.ModelMid||live.LastIcon!=good.LastIcon)
            throw new Exception("typing hid or moved status icons");
    }
    if(!gate.Observe(live,good,true,true,false,scale,t+=500))throw new Exception("IME closed");
    var moved=layout((int)(-80*scale));
    if(!gate.Observe(live,moved,true,true,true,scale,t+=185)||live.LastIcon!=good.LastIcon)
        throw new Exception("lost icons while the IME covered the transition");
    if(!gate.Observe(live,moved,true,true,false,scale,t+=500)||live.LastIcon!=moved.LastIcon)
        throw new Exception("did not move on first clear sample after IME");
    var resized=layout((int)(-80*scale));resized.MeasuredRight-=(int)(40*scale);
    if(!gate.Observe(live,resized,false,true,false,scale,t+=370)||live.LastIcon!=moved.LastIcon)
        throw new Exception("partial edge cleared the last position");
  }
  static void Stress(double scale){
    if(Dock.PopupSize(3840,2039,scale)||!Dock.PopupSize((int)(244*scale),(int)(46*scale),scale))throw new Exception("popup classification");
    var live=new Dock();var gate=new DockFilter();var rng=new Random(107);
    bool shown=false;long ms=0;
    for(int i=0;i<1000;i++){
        int left=(int)((i%2==0?550:96)*scale);
        int right=left+(int)((i%2==0?630:420)*scale);
        int picker=right-(int)((135+rng.Next(92))*scale);
        bool ring=i%3==0;int center=(int)(400*scale);
        var sample=new Dock{MeasuredLeft=left,Left=left,MeasuredRight=right,ComposerRight=right,
            Picker=picker,NativeRing=ring,ModelMid=center,LastIcon=Dock.LastCenter(picker,scale,ring)};
        int old=live.Picker;
        for(int j=0;j<5;j++){
            if(gate.Observe(live,sample,false,shown,true,scale,ms+=185)!=shown||live.Picker!=old)
                throw new Exception("lost or moved during transition");
        }
        ms+=500;
        if(gate.Observe(live,sample,false,shown,false,scale,ms+=185)!=shown)throw new Exception("gap during partial measurement");
        shown=gate.Observe(live,sample,true,shown,false,scale,ms+=185);
        if(!shown||live.LastIcon!=sample.LastIcon||live.ModelMid!=center)throw new Exception("settled anchor");
        int pitch=Math.Min(26,(live.Available(scale)-2)/4);
        int width=(int)Math.Ceiling((4*pitch+2)*scale);
        if(live.StripX(width,pitch,scale)<left-1||live.StripX(width,pitch,scale)+width>=picker)
            throw new Exception("hit target collision");
        for(int j=0;j<8;j++){
            sample.ModelMid=center+rng.Next(-1,2);
            if(!gate.Update(live,sample,true,false,scale,ms+=185)||live.ModelMid!=center)
                throw new Exception("drift");
        }
    }
  }
  static void CheckSelectorMotion(double scale){
    var motion=new SelectorMotion();
    Func<int,int,Dock> place=(x,y)=>new Dock{Picker=(int)Math.Round(x*scale),ModelMid=(int)Math.Round(y*scale)};
    var live=place(1072,779);
    var stray=place(450,367);
    if(!motion.Accept(null,live,false,scale,0))throw new Exception("initial selector delayed");
    for(int i=0;i<200;i++){
        int at=1+200*i;
        if(motion.Accept(live,stray,false,scale,at))throw new Exception("accepted a single bad position");
        if(!motion.Accept(live,live,false,scale,at+60))throw new Exception("normal position delayed");
        if(motion.Accept(live,stray,false,scale,at+120))throw new Exception("remembered stale candidate");
        motion.Reset();
    }
    if(!motion.Accept(live,place(600,779),false,scale,41000))throw new Exception("sidebar lag");
    if(!motion.Accept(live,place(1072,738),false,scale,41020))throw new Exception("small vertical adjustment delayed");
    if(motion.Accept(live,stray,false,scale,41100)||motion.Accept(live,stray,false,scale,41120))
        throw new Exception("candidate accepted too soon");
    if(motion.Accept(live,place(750,367),false,scale,41160))throw new Exception("different target confirmed");
    if(!motion.Accept(live,place(749,366),false,scale,41220))throw new Exception("stable new row rejected");
    if(motion.Accept(live,stray,false,scale,42000)||motion.Accept(live,stray,false,scale,43000))
        throw new Exception("expired read reused");
    if(!motion.Accept(live,stray,true,scale,43001))throw new Exception("real window movement delayed");
  }
  static int Main(string[] a){
    foreach(double scale in new[]{1,1.25,1.5,2,2.5,3})CheckSelectorMotion(scale);
    Console.WriteLine("PASS | 1200 transient jumps rejected, stable row confirmed, horizontal and host movement immediate");
    foreach(double scale in new[]{1,1.25,1.5,2,2.5,3})Typing(scale);
    Console.WriteLine("PASS | 1440 typing frames / clipped edge / IME gaps / real pane changes");
    foreach(double scale in new[]{1,1.25,1.5,2,2.5,3})Stress(scale);
    Console.WriteLine("PASS | 6000 alternating pane layouts / 90000 samples / no permission or selector overlap");
    foreach(double scale in new[]{1,1.25,1.5,2,2.5,3})Stable(scale);
    Console.WriteLine("PASS | pane transitions, IME occlusion, false positives and loss across six scales");
    if(ContextOption.Parse(new StringReader("[desktop]\nshow-context-window-usage = false # off"))!=false||
       ContextOption.Parse(new StringReader("[desktop]\nshow-context-window-usage = true"))!=true||
       ContextOption.Parse(new StringReader("[other]\nshow-context-window-usage = false"))!=null)return 2;
    foreach(double s in new[]{1,1.25,1.5,2,2.5,3})foreach(int width in new[]{130,168,197,235})Toggle(width,s);
    Console.WriteLine("PASS | 192 context ring toggles with previous strip and model widths");
    int anchors=0;
    foreach(double s in new[]{1,1.25,1.5,2,2.5,3})foreach(int width in new[]{130,168,197,235}){
        foreach(int dy in new[]{-1,0,1,2,3}){
            int x=(int)((715-width)*s),y=(int)(60*s),height=(int)(10*s),top=y-height/2+dy;
            using(var b=new Bitmap((int)(740*s),(int)(112*s))){
                using(var g=Graphics.FromImage(b)){
                    g.Clear(Color.FromArgb(52,52,53));
                    for(int i=0;i<60;i+=6)g.FillRectangle(Brushes.White,x+(int)(i*s),top,Math.Max(2,(int)(3*s)),height);
                }
                var d=new Dock();d.LoadFixture(b);int center=d.ModelLine(x,y,52,s);
                if(Math.Abs(center-top-height*.5)>.51)throw new Exception("label centre");
                foreach(bool on in new[]{false,true,false}){
                    d.Picker=x;d.LastIcon=Dock.LastCenter(x,s,on);int pitch=26;
                    int w=(int)Math.Ceiling((4*pitch+2)*s);
                    double gray=d.StripX(w,pitch,s)+w*.5+1.5*pitch*s;
                    if(Math.Abs(gray-(x-(on?47:21)*s))>1.01)throw new Exception("last icon centre");
                    anchors++;
                }
            }
        }
    }
    Console.WriteLine("PASS | explicit settings, missing key, "+anchors+" horizontal and vertical placements");
    if(a.Length==0)return 0;
    if(a.Length>2)using(var full=new Bitmap(a[2])){
        var d=new Dock{ShowUsage=false};
        var stale=new Dock{Left=10,Picker=477,LastIcon=425,ComposerRight=1024,ModelMid=190};
        if(!d.Match(full,2.5,stale)||!d.UnsafeAfterLayout(stale,2.5))throw new Exception("stale full access overlay");
        int x=d.StripX(265,26,2.5);
        Console.WriteLine("Full access fixture | selector={0} strip={1}..{2} center={3}",d.Picker,x,x+265,d.ModelMid);
        if(Math.Abs(d.Picker-1366)>3||Math.Abs(d.ModelMid-192)>2||x<1070||x+265>=d.Picker)throw new Exception("misplaced icons");
    }
    if(a.Length>1)using(var ime=new Bitmap(a[1])){
        var previous=new Dock{Picker=748,ModelMid=168,LastIcon=695,Left=120,ComposerRight=1200};
        var measured=new Dock();var filter=new DockFilter();
        bool detected=measured.Match(ime,2.5,previous);
        if(detected||!measured.Obscured)throw new Exception("unrecognized input overlay");
        var falseLabel=new Dock{Picker=384,ModelMid=154,LastIcon=331,Left=120,ComposerRight=1200};
        for(int i=0;i<100;i++){
            bool blocked=i%3!=2&&measured.Obscured;
            if(!filter.Update(previous,falseLabel,true,blocked,2.5,i*185)||previous.LastIcon!=695||previous.ModelMid!=168)
                throw new Exception("IME changed anchor");
        }
        Console.WriteLine("PASS | supplied IME overlay held X=695 Y=168 through 100 frames including dropouts");
    }
    using(var b=new Bitmap(a[0])){
        Dock d=new Dock();
        foreach(bool on in new[]{true,false,true,false}){
            d.ShowUsage=on;
            if(!d.Match(b,2.5))return 2;
            Console.WriteLine("reference | picker={0} native={1} icon={2} Y={3} offset from plus={4}",d.Picker,d.NativeRing,d.LastIcon,d.ModelMid,d.ModelMid-d.Center);
            if(Math.Abs(d.LastIcon-(on?1267:1332))>2||Math.Abs(d.ModelMid-237)>2||d.NativeRing!=on)return 1;
        }
        return 0;
    }
  }
}
}
#endif



