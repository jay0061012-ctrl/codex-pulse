using System;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Media.Animation;
using System.Windows.Threading;
using Forms=System.Windows.Forms;
using D=System.Drawing;

namespace Pulse {
internal partial class Companion {
    readonly HoverState hover=new HoverState();
    readonly Stopwatch timer=Stopwatch.StartNew();
    Window fly;
    IntPtr flyHandle;
    int shown;
    View displayed;
    D.Rectangle focusSlot,flyBounds;
    DispatcherTimer pointer;
    [DllImport("user32.dll",EntryPoint="GetWindowLongPtrW")]static extern IntPtr StyleOf(IntPtr hwnd,int index);
    [DllImport("user32.dll",EntryPoint="SetWindowLongPtrW")]static extern IntPtr SetStyleOf(IntPtr hwnd,int index,IntPtr value);
    void InitHover(){
        pointer=new DispatcherTimer(DispatcherPriority.Input){Interval=TimeSpan.FromMilliseconds(16)};
        pointer.Tick+=(s,e)=>Inspect();
        ui.Mini.MouseEnter+=(s,e)=>{if(!open&&!menuUp){pointer.Start();Inspect();}};
        ui.Mini.MouseMove+=(s,e)=>{if(!open&&!menuUp&&!pointer.IsEnabled)pointer.Start();};
        ui.Details=page=>{ClearHover();SetOpen(true,true);ui.Go(page);};
    }
    void MakeWindow(){
        fly=new Window{Title="Codex Pulse · 悬停详情",WindowStyle=WindowStyle.None,ResizeMode=ResizeMode.NoResize,
            ShowInTaskbar=false,AllowsTransparency=true,Background=Brushes.Transparent,ShowActivated=false,
            Topmost=true,Width=Dashboard.FlyWidth,Height=120,Left=-18000,Top=-18000,WindowStartupLocation=WindowStartupLocation.Manual};
        flyHandle=new WindowInteropHelper(fly).EnsureHandle();
        SetStyleOf(flyHandle,-20,new IntPtr(StyleOf(flyHandle,-20).ToInt64()|0x08000080L));
    }
    void ClearHover(){
        hover.Reset();if(pointer!=null)pointer.Stop();
        if(shown>0){if(fly!=null)fly.Hide();shown=0;displayed=null;ui.Highlight(0);
            if(!shutdown&&ui.Follow&&inline!=null)PositionChanged();}
        focusSlot=flyBounds=D.Rectangle.Empty;
    }
    void Inspect(){
        if(open||menuUp||dragging||shutdown||!StripVisible){ClearHover();return;}
        int fg=Pid(GetForegroundWindow());
        if(fg!=pid&&(fg!=hostPid||hostPid==0)&&!standalone){ClearHover();return;}
        D.Point pt;R r;
        if(!GetCursorPos(out pt)||!GetWindowRect(StripHandle,out r)){ClearHover();return;}
        InspectAt(pt,r);
    }
    void InspectAt(D.Point pt,R r){
        double stride=ui.Pitch*dpi;
        double origin=(r.Left+r.Right)*.5-stride*2;
        int chip=0;
        if(pt.X>=r.Left&&pt.X<r.Right&&pt.Y>=r.Top&&pt.Y<r.Bottom)
            chip=1+Math.Max(0,Math.Min(3,(int)Math.Floor((pt.X-origin)/stride)));
        bool over=shown>0&&HoverState.Within(pt,focusSlot,flyBounds);
        int id=hover.Update(timer.ElapsedMilliseconds,chip,over);
        if(id==0){
            if(shown>0){fly.Hide();shown=0;displayed=null;ui.Highlight(0);
                if(ui.Follow&&inline!=null)PositionChanged();}
            if(!hover.Tracking)pointer.Stop();
            return;
        }
        D.Rectangle slot=new D.Rectangle((int)Math.Round(origin+(id-1)*stride),r.Top,(int)Math.Round(stride),r.Height);
        if(shown==id&&displayed==ui.V&&slot==focusSlot)return;
        if(fly==null)MakeWindow();
        bool entering=shown==0;
        ui.Highlight(id);
        var content=ui.Flyout(id);
        content.Measure(new Size(Dashboard.FlyWidth,double.PositiveInfinity));
        int width=(int)Math.Ceiling(Dashboard.FlyWidth*dpi),height=(int)Math.Ceiling((Math.Ceiling(content.DesiredSize.Height)+1)*dpi);
        D.Rectangle area=Forms.Screen.FromHandle(StripHandle).WorkingArea;
        var bounds=HoverState.Place(slot,area,width,height,dpi);
        if(bounds.Height<height){
            var sc=new ScrollViewer{Content=content,VerticalScrollBarVisibility=ScrollBarVisibility.Hidden,HorizontalScrollBarVisibility=ScrollBarVisibility.Disabled,CanContentScroll=false};
            fly.Content=sc;
        }else fly.Content=content;
        focusSlot=slot;flyBounds=bounds;shown=id;displayed=ui.V;
        if(ui.Follow&&inline!=null)PositionChanged();
        if(entering&&SystemParameters.ClientAreaAnimation){
            var length=new Duration(TimeSpan.FromMilliseconds(160));
            var easing=new CubicEase{EasingMode=EasingMode.EaseOut};
            content.BeginAnimation(UIElement.OpacityProperty,new DoubleAnimation(.1,1,length){EasingFunction=easing});
            var move=new TranslateTransform();content.RenderTransform=move;
            move.BeginAnimation(TranslateTransform.YProperty,new DoubleAnimation(bounds.Top<slot.Top?4:-4,0,length){EasingFunction=easing});
        }
        SetWindowPos(flyHandle,new IntPtr(-1),bounds.Left,bounds.Top,bounds.Width,bounds.Height,0x10);
        if(!fly.IsVisible)fly.Show();
        SetWindowPos(flyHandle,new IntPtr(-1),bounds.Left,bounds.Top,bounds.Width,bounds.Height,0x10);
    }
}
}
