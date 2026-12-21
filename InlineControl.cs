using System;
using System.Threading;
using System.Runtime.InteropServices;
using System.Windows.Threading;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows;
using F=System.Windows.Forms;
using D=System.Drawing;

namespace Pulse {
// Only the small native child shares a window hierarchy with the host.
// It has its own message loop. It never waits on WPF, UI Automation, disk
// access or a dashboard refresh. No subclassing or reparenting of host HWNDs.
internal sealed class InlineControl : IDisposable {
    const int Child=0x40000000,ClipSiblings=0x04000000,Direct=0x200000,
        NoActivate=0x08000000,NoParentNotify=4;
    [DllImport("user32.dll")]static extern bool IsWindow(IntPtr h);
    [DllImport("user32.dll")]static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")]static extern IntPtr GetParent(IntPtr h);
    [DllImport("user32.dll")]static extern IntPtr GetWindow(IntPtr h,int cmd);
    [DllImport("user32.dll")]static extern uint GetWindowThreadProcessId(IntPtr h,out int pid);
    [DllImport("user32.dll")]static extern bool ScreenToClient(IntPtr h,ref D.Point pt);
    [DllImport("user32.dll")]static extern bool ClientToScreen(IntPtr h,ref D.Point pt);
    [DllImport("user32.dll")]static extern bool SetWindowPos(IntPtr h,IntPtr after,int x,int y,int w,int height,int flags);
    [DllImport("user32.dll")]static extern IntPtr GetWindowDpiAwarenessContext(IntPtr h);
    [DllImport("user32.dll")]static extern IntPtr GetThreadDpiAwarenessContext();
    [DllImport("user32.dll")]static extern bool AreDpiAwarenessContextsEqual(IntPtr a,IntPtr b);
    [DllImport("user32.dll")]static extern IntPtr SetCapture(IntPtr h);
    [DllImport("user32.dll")]static extern IntPtr GetCapture();
    [DllImport("user32.dll")]static extern bool ReleaseCapture();
    sealed class ChildWindow : F.NativeWindow {
        readonly InlineControl owner;
        int pressed;
        D.Point down;
        D.Rectangle original;
        double stride,dpi;
        internal ChildWindow(IntPtr parent,InlineControl owner){
            this.owner=owner;
            CreateHandle(new F.CreateParams{Parent=parent,Caption="Codex Pulse · 内嵌状态条",
                Style=Child|ClipSiblings,ExStyle=Direct|NoActivate|NoParentNotify,
                Width=1,Height=1});
#if WINDOW_TEST
            // This native surface is composed independently of WPF opacity.
            // Establish an empty clip before the child can ever be shown.
            WindowChecks.ClipTestChild(Handle);
#endif
        }
        void CancelPress(){
            pressed=0;
            if(Handle!=IntPtr.Zero&&GetCapture()==Handle)ReleaseCapture();
        }
        void Pointer(int msg,IntPtr coordinates){
            long xy=coordinates.ToInt64();
            int x=(short)xy,y=(short)(xy>>16);
            var pt=new D.Point(x,y);
            if(!ClientToScreen(Handle,ref pt)){CancelPress();return;}
            if(msg==0x201||msg==0x203){
                // Resolve the target on the input thread against the frame
                // actually displayed, before the next WPF layout can run.
                var frame=owner.displayed;
                if(frame==null)return;
                original=new D.Rectangle(pt.X-x,pt.Y-y,frame.Bounds.Width,frame.Bounds.Height);
                down=pt;stride=frame.Stride;dpi=frame.Dpi;
                pressed=HoverState.ChipAt(pt,original,stride);
#if !WINDOW_TEST
                // A narrowing strip can move out from under a stationary
                // pointer. Only capture during a genuine press on our child.
                if(pressed>0)SetCapture(Handle);
#endif
                return;
            }
            if(pressed==0)return;
            int id=pressed;
            bool valid=HoverState.Clicked(id,HoverState.ChipAt(pt,original,stride),down,pt,dpi);
            if(msg==0x200&&valid)return;
            CancelPress();
            if(msg==0x202&&valid)owner.mouse(Handle,msg,pt,id);
        }
        protected override void WndProc(ref F.Message m){
            switch(m.Msg){
                case 0x14: case 0x84: m.Result=new IntPtr(1);return; // No background erase, HTCLIENT
                case 0x21: m.Result=new IntPtr(3);return; // MA_NOACTIVATE
                case 0x201: case 0x202: case 0x203:
                    Pointer(m.Msg,m.LParam);return;
                case 0x200:
                    if(pressed!=0&&(m.WParam.ToInt64()&1)==0)CancelPress();
                    if(pressed!=0)Pointer(m.Msg,m.LParam);
                    else owner.mouse(Handle,m.Msg,D.Point.Empty,0);
                    return;
                case 0x205: owner.mouse(Handle,m.Msg,D.Point.Empty,0);return;
                case 0x204: CancelPress();return;
                case 0x7b: return;
                case 0x215: pressed=0;break; // WM_CAPTURECHANGED
                case 0x1f: case 0x02: CancelPress();break; // Cancel mode or destroy
            }
            base.WndProc(ref m);
        }
    }
    sealed class Frame {
        internal IntPtr Parent;
        internal int Pid;
        internal D.Rectangle Bounds;
        internal double Stride,Dpi;
        internal byte[] Pixels;
    }
    readonly object gate=new object();
    readonly Action<IntPtr,int,D.Point,int> mouse;
    Dispatcher pump;
    bool queued,stopped;
    Frame pending,displayed;
    ChildWindow child;
    InlineSurface canvas;
    IntPtr handle;
    internal IntPtr Handle{get{return Interlocked.CompareExchange(ref handle,IntPtr.Zero,IntPtr.Zero);}}
    internal InlineControl(Action<IntPtr,int,D.Point,int> onMouse){
        mouse=onMouse;
        var thread=new Thread(Run){Name="Pulse inline control",IsBackground=true};
        thread.SetApartmentState(ApartmentState.STA);
        thread.Start();
    }
    void Run(){
        lock(gate){
            if(stopped)return;
            pump=Dispatcher.CurrentDispatcher;
            Queue();
        }
        try{Dispatcher.Run();}finally{Release();}
    }
    void Queue(){
        if(pump==null||queued)return;
        queued=true;
        pump.BeginInvoke(DispatcherPriority.Normal,new Action(Flush));
    }
    void Release(){
        Interlocked.Exchange(ref handle,IntPtr.Zero);
        if(canvas!=null){canvas.Dispose();canvas=null;}
        var old=child;child=null;displayed=null;
        if(old!=null&&old.Handle!=IntPtr.Zero&&IsWindow(old.Handle))old.DestroyHandle();
    }
    void Flush(){
        Frame next;
        lock(gate){
            queued=false;
            if(stopped){pump.BeginInvokeShutdown(DispatcherPriority.Send);return;}
            next=pending;
        }
        try{
            int id;
            if(next==null||GetWindowThreadProcessId(next.Parent,out id)==0||id!=next.Pid){Release();return;}
            if(child==null||!IsWindow(child.Handle)||GetParent(child.Handle)!=next.Parent){
                Release();
                if(!AreDpiAwarenessContextsEqual(GetThreadDpiAwarenessContext(),GetWindowDpiAwarenessContext(next.Parent)))return;
                child=new ChildWindow(next.Parent,this);
                if(GetParent(child.Handle)!=next.Parent){Release();return;}
            }
            var h=child.Handle;var r=next.Bounds;
            if(displayed==null||displayed.Pixels!=next.Pixels){
                if(canvas==null)canvas=new InlineSurface(h);
                canvas.Draw(r.Size,next.Pixels);
            }
            if(displayed==null||displayed.Bounds!=r||!IsWindowVisible(h)||GetWindow(h,3)!=IntPtr.Zero){
                if(!SetWindowPos(h,IntPtr.Zero,r.X,r.Y,r.Width,r.Height,0x50))return;
            }
            displayed=next;
            Interlocked.Exchange(ref handle,h);
        }catch(System.ComponentModel.Win32Exception){Release();}
        catch(InvalidOperationException){Release();}
        catch(COMException){Release();}
    }
    // Render once per actual content, scale or highlight change. A layout
    // transition moves the same child, without replacing or clearing its image.
    object content;
    int hot=-1,width,height;
    double scale;
    byte[] pixels;
    internal void Present(IntPtr parent,int pid,Dashboard ui,D.Rectangle bounds,double dpi,int highlighted){
        int w=bounds.Width,h=bounds.Height;
        int trim=Math.Max(0,(int)Math.Round((w-(3*ui.Pitch+20)*dpi)/2));
        var p=new D.Point(bounds.X+trim,bounds.Y);
        if(!ScreenToClient(parent,ref p))return;
        var client=new D.Rectangle(p.X,p.Y,w-trim*2,h);
        if(content!=ui.Mini.Child||hot!=highlighted||width!=w||height!=h||scale!=dpi){
            var size=new Size(w/dpi,h/dpi);
            ui.Mini.Measure(size);ui.Mini.Arrange(new Rect(size));ui.Mini.UpdateLayout();
            var bitmap=new RenderTargetBitmap(w,h,96*dpi,96*dpi,PixelFormats.Pbgra32);
            bitmap.Render(ui.Mini);
            var data=new byte[client.Width*h*4];
            bitmap.CopyPixels(new Int32Rect(trim,0,client.Width,h),data,client.Width*4,0);
#if WINDOW_TEST
            WindowChecks.ClearTestPixels(data);
#endif
            content=ui.Mini.Child;hot=highlighted;width=w;height=h;scale=dpi;pixels=data;
        }
        lock(gate){
            if(stopped)return;
            pending=new Frame{Parent=parent,Pid=pid,Bounds=client,Stride=ui.Pitch*dpi,Dpi=dpi,Pixels=pixels};
            Queue();
        }
    }
    internal void Clear(){lock(gate){if(pending!=null){pending=null;Queue();}}}
    public void Dispose(){lock(gate){stopped=true;pending=null;Queue();}}
}
}

