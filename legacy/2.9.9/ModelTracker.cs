using System;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Threading;
using System.Windows;
using System.Windows.Automation;

namespace Pulse {
// Only completed UIA scans can vote against the composer. A failed read,
// focus change or obscured selector is not a page transition.
internal sealed class ComposerPresence {
    internal volatile bool Visible;
    long missingSince=-1;
    internal bool Observe(bool present,int visibleButtons,long now){
        bool old=Visible;
        if(present){missingSince=-1;Visible=true;}
        else if(visibleButtons<3)missingSince=-1;
        else if(missingSince<0)missingSince=now;
        else if(now-missingSince>=120)Visible=false;
        return old!=Visible;
    }
}
// Read the selector's actual button, even behind the IME or another window.
// For route checks read only this button's label, never the editor value.
internal sealed class ModelTracker : IDisposable {
    [StructLayout(LayoutKind.Sequential)]
    struct Frame {
        public int Left,Top,Right,Bottom;
        internal bool Moved(Frame prior){
            return Left!=prior.Left||Top!=prior.Top||Right!=prior.Right||Bottom!=prior.Bottom;
        }
    }
    [DllImport("user32.dll")]static extern bool GetWindowRect(IntPtr window,out Frame frame);
    sealed class Target {
        internal IntPtr Handle;
        internal int Pid;
        internal double Dpi;
        internal bool Native;
        internal readonly ComposerPresence Composer=new ComposerPresence();
    }
    sealed class Fix {
        internal Target For;
        internal Dock Geometry;
        internal PickerHistory.Reading Selection;
        internal long At;
    }
    readonly AutoResetEvent changed=new AutoResetEvent(false);
    readonly Action notify;
    readonly Stopwatch clock=Stopwatch.StartNew();
    readonly SelectorMotion motion=new SelectorMotion();
    Frame lastFrame;
    volatile Target target;
    volatile Fix latest;
    volatile bool stopped,foreground;
    AutomationElement button,body,access;
    Rect priorBounds=Rect.Empty;
    long checkRow,boostUntil;
    internal void Wake(){
        if(stopped)return;
        Interlocked.Exchange(ref boostUntil,clock.ElapsedMilliseconds+460);
        changed.Set();
    }
    internal ModelTracker(Action signal){
        notify=signal;
        var worker=new Thread(Watch){Name="Pulse model position",IsBackground=true};
        worker.SetApartmentState(ApartmentState.MTA);
        worker.Start();
    }
    internal Dock Follow(IntPtr window,int pid,double dpi,bool native,bool active){
        var t=target;
        bool resume=active&&!foreground;
        foreground=active;
        if(window==IntPtr.Zero){
            if(t!=null){target=null;latest=null;changed.Set();}
            return null;
        }
        if(t==null||t.Handle!=window||t.Pid!=pid||t.Native!=native||t.Dpi!=dpi){
            target=new Target{Handle=window,Pid=pid,Dpi=dpi,Native=native};
            changed.Set();return null;
        }
        if(resume)Wake();
        var f=latest;
        return f!=null&&f.For==t&&clock.ElapsedMilliseconds-f.At<450?f.Geometry:null;
    }
    internal bool HasComposer {
        get{var t=target;return t!=null&&t.Composer.Visible;}
    }
    internal PickerHistory.Reading Selection(IntPtr window){
        var f=latest;
        return f!=null&&f.For==target&&f.For.Handle==window&&clock.ElapsedMilliseconds-f.At<600?f.Selection:null;
    }
    public void Dispose(){stopped=true;changed.Set();}
    void Forget(){button=body=access=null;priorBounds=Rect.Empty;checkRow=0;motion.Reset();}
    static readonly OrCondition controls=new OrCondition(
        new PropertyCondition(AutomationElement.ControlTypeProperty,ControlType.Button),
        new PropertyCondition(AutomationElement.ControlTypeProperty,ControlType.Edit));
    bool Bind(Target t){
        var root=AutomationElement.FromHandle(t.Handle);
        if(root==null||root.Current.ProcessId!=t.Pid)return false;
        var frame=root.Current.BoundingRectangle;
        var req=new CacheRequest();
        req.Add(AutomationElement.ControlTypeProperty);
        req.Add(AutomationElement.ClassNameProperty);
        req.Add(AutomationElement.BoundingRectangleProperty);
        req.Add(AutomationElement.IsOffscreenProperty);
        AutomationElementCollection all;
        using(req.Activate())all=root.FindAll(TreeScope.Descendants,controls);
        double best=double.NegativeInfinity;
        bool composer=false;int visible=0;
        foreach(AutomationElement b in all){
            string style=b.Cached.ClassName??"";
            var r=b.Cached.BoundingRectangle;
            if(b.Cached.IsOffscreen||r.IsEmpty||r.Width<=0||r.Height<=0||!r.IntersectsWith(frame))continue;
            if(b.Cached.ControlType==ControlType.Edit){
                if(style.Contains("ProseMirror")){
                    var owner=TreeWalker.RawViewWalker.GetParent(b);
                    if(owner!=null&&(owner.Current.ClassName??"").Contains("ComposerLayoutBody"))composer=true;
                }
                continue;
            }
            visible++;
            if(style.Contains("token-button-composer"))composer=true;
            if(!style.Contains("/composer-control:")||!style.Contains("h-token-button-composer"))continue;
            if(r.Bottom<=best)continue;
            var parent=TreeWalker.RawViewWalker.GetParent(b);
            if(parent==null||!(parent.Current.ClassName??"").Contains("ComposerLayoutBody"))continue;
            button=b;body=parent;best=r.Bottom;
        }
        if(button==null){
            if(t==target&&t.Composer.Observe(composer,visible,clock.ElapsedMilliseconds)){
                if(!composer)latest=null;
                notify();
            }
            return false;
        }
        // The permission button may become narrower with the sidebar open.
        var bounds=body.Current.BoundingRectangle;var model=button.Cached.BoundingRectangle;
        double end=bounds.Left;
        foreach(AutomationElement b in all){
            var r=b.Cached.BoundingRectangle;
            if(b.Cached.IsOffscreen||r.IsEmpty||r.Left<bounds.Left||r.Right>model.Left+1||
               Math.Abs(r.Top-model.Top)>3*t.Dpi||r.Right<=end)continue;
            if(!(b.Cached.ClassName??"").Contains("h-token-button-composer"))continue;
            access=b;end=r.Right;
        }
        return true;
    }
    Dock Read(Target t,Rect model){
        var row=body.Current.BoundingRectangle;
        if(model.IsEmpty||row.IsEmpty||model.Height<12*t.Dpi||model.Height>54*t.Dpi||
           model.Width<10*t.Dpi||!row.IntersectsWith(model)||row.Width<110*t.Dpi)return null;
        double scale=model.Height/28;
        if(Math.Abs(scale-t.Dpi)<.06*t.Dpi)scale=t.Dpi;
        // The first glyph is inset by the button padding, border and side bearing.
        int picker=(int)Math.Round(model.Left+Math.Min(9.6*scale,model.Width*.36));
        int mid=(int)Math.Round(model.Top+model.Height*.5);
        int left=(int)Math.Round(row.Left+114*scale);
        if(access!=null){
            try{
                Rect r=access.Current.BoundingRectangle;
                if(!r.IsEmpty&&r.Right<=model.Left+1&&r.Left>=row.Left&&Math.Abs(r.Top-model.Top)<3*scale)
                    left=(int)Math.Ceiling(r.Right);
            }catch(ElementNotAvailableException){access=null;}
        }
        int last=Dock.LastCenter(picker,scale,t.Native);
        return new Dock{Left=left,Right=last+(int)Math.Round(14*t.Dpi),Center=mid,
            ModelMid=mid+(int)Math.Round(.8*scale),LastIcon=last,Picker=picker,NativeRing=t.Native,
            ComposerRight=(int)Math.Round(row.Right),Scale=scale};
    }
    // Keep idle geometry reads sparse. Foreground row/selection samples
    // still arrive about every 160 ms, with a brief burst during motion.
    internal static int PollDelay(bool active,bool moving){
        return active?(moving?4:40):200;
    }
    void Watch(){
        Target bound=null;long fastUntil=0;
        while(!stopped){
            var t=target;
            if(t!=bound){bound=t;Forget();}
            if(t==null){changed.WaitOne();continue;}
            try{
                if(button==null&&!Bind(t)){Forget();changed.WaitOne(t.Composer.Visible?125:320);continue;}
                var model=button.Current.BoundingRectangle;
                long now=clock.ElapsedMilliseconds;
                if(model.IsEmpty||model.Width<=0||(now>=checkRow&&button.Current.IsOffscreen)){Forget();changed.WaitOne(25);continue;}
                var previous=latest;
                bool moved=model!=priorBounds||previous==null||previous.For!=t;
                if(!moved)motion.Reset();
                if(moved||now>=checkRow){
                    var geometry=Read(t,model);
                    if(geometry==null){Forget();changed.WaitOne(25);continue;}
                    if(t!=target||stopped)continue;
                    // An animation can advance between the row and selector reads.
                    if(moved&&model!=button.Current.BoundingRectangle){motion.Reset();changed.WaitOne(PollDelay(foreground,true));continue;}
                    Frame frame;
                    if(!GetWindowRect(t.Handle,out frame)){Forget();changed.WaitOne(60);continue;}
                    var prior=previous!=null&&previous.For==t?previous.Geometry:null;
                    if(!motion.Accept(prior,geometry,frame.Moved(lastFrame),t.Dpi,now)){
                        // Retain both the last accepted geometry and selector
                        // label until this candidate survives a fresh read.
                        changed.WaitOne(SelectorMotion.ConfirmMs);continue;
                    }
                    lastFrame=frame;
                    priorBounds=model;checkRow=now+150;
                    ModelChoice selected=ModelChoice.Empty;
                    try{selected=ModelChoice.ParsePicker(button.Current.Name);}catch(ElementNotAvailableException){}
                    var sample=new PickerHistory.Reading{At=DateTimeOffset.UtcNow.ToUnixTimeMilliseconds(),Choice=selected};
                    latest=new Fix{For=t,Geometry=geometry,At=now,Selection=sample};
                    if(t.Composer.Observe(true,0,now)||moved||previous.Geometry.Left!=geometry.Left||previous.Geometry.ComposerRight!=geometry.ComposerRight||
                       now-previous.At>=450){
                        fastUntil=now+360;
                        notify();
                    }
                }
                changed.WaitOne(PollDelay(foreground,now<fastUntil||now<Interlocked.Read(ref boostUntil)));
            }catch(Exception){
                // Electron can replace the entire composer while a pane opens.
                // The WPF window keeps its last valid position during reacquisition.
                Forget();changed.WaitOne(60);
            }
        }
        changed.Dispose();
    }
}
}
