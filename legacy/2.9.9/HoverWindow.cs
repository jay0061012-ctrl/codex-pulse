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
    int naturalHeight;
    double cardDpi;
    DispatcherTimer pointer;
    [DllImport("user32.dll",EntryPoint="GetWindowLongPtrW")]static extern IntPtr StyleOf(IntPtr hwnd,int index);
    [DllImport("user32.dll",EntryPoint="SetWindowLongPtrW")]static extern IntPtr SetStyleOf(IntPtr hwnd,int index,IntPtr value);
    void InitHover(){
        pointer=new DispatcherTimer(DispatcherPriority.Input){Interval=TimeSpan.FromMilliseconds(16)};
        pointer.Tick+=(s,e)=>Inspect();
        ui.Mini.MouseEnter+=(s,e)=>{if(!open&&!menuUp){pointer.Start();Inspect();}};
        ui.Mini.MouseMove+=(s,e)=>{if(!open&&!menuUp&&!pointer.IsEnabled)pointer.Start();};
        ui.Details=page=>SetOpen(true,true,page);
    }
    void MakeWindow(){
        fly=new Window{Title="Codex Pulse · 悬停详情",WindowStyle=WindowStyle.None,ResizeMode=ResizeMode.NoResize,
            ShowInTaskbar=false,AllowsTransparency=true,Background=Brushes.Transparent,ShowActivated=false,
            Topmost=true,Width=Dashboard.FlyWidth,Height=120,Left=-18000,Top=-18000,WindowStartupLocation=WindowStartupLocation.Manual};
        flyHandle=new WindowInteropHelper(fly).EnsureHandle();
        SetStyleOf(flyHandle,-20,new IntPtr(StyleOf(flyHandle,-20).ToInt64()|0x08000080L));
    }
    void HideCard(){
        if(shown==0)return;
        if(fly!=null){fly.Hide();fly.Content=null;}
        shown=0;displayed=null;ui.Highlight(0);
        if(!shutdown&&ui.Follow&&inline!=null)PositionChanged();
        focusSlot=flyBounds=D.Rectangle.Empty;
    }
    void ClearHover(){
        hover.Reset();if(pointer!=null)pointer.Stop();
        downChip=0;HideCard();
    }
    void Inspect(){
        if((open&&!(ui.Follow&&ui.Pinned&&shown>0))||menuUp||dragging||shutdown||!StripVisible){ClearHover();return;}
        int fg=Pid(GetForegroundWindow());
        if(fg!=pid&&(fg!=hostPid||hostPid==0)&&!standalone){ClearHover();return;}
        D.Point pt;R r;
        if(!GetCursorPos(out pt)||!GetWindowRect(StripHandle,out r)){ClearHover();return;}
        InspectAt(pt,r);
    }
    void InspectAt(D.Point pt,R r,int click=0){
        // A live snapshot must not replace an Expand button between down and up.
        if(shown>0&&fly.IsMouseCaptureWithin)return;
        double stride=ui.Pitch*dpi;
        double origin=(r.Left+r.Right)*.5-stride*2;
        int id=hover.Track(timer.ElapsedMilliseconds,pt,D.Rectangle.FromLTRB(r.Left,r.Top,r.Right,r.Bottom),
            stride,focusSlot,flyBounds,click);
        if(id==0){
            HideCard();
            if(!hover.Tracking)pointer.Stop();
            return;
        }
        D.Rectangle slot=new D.Rectangle((int)Math.Round(origin+(id-1)*stride),r.Top,(int)Math.Round(stride),r.Height);
        bool same=shown==id&&displayed==ui.V&&cardDpi==dpi&&slot==focusSlot;
        if(!same)ShowCard(id,slot,Forms.Screen.FromHandle(StripHandle).WorkingArea);
        else if(click!=0&&SystemParameters.ClientAreaAnimation){
            // A repeated click acknowledges the already-visible card without
            // opening a detail page or resetting its scroll position.
            var sc=fly.Content as ScrollViewer;
            var panel=(Border)(sc==null?fly.Content:sc.Content);
            var border=(SolidColorBrush)panel.BorderBrush;
            if(border.IsFrozen)panel.BorderBrush=border=border.Clone();
            border.BeginAnimation(SolidColorBrush.ColorProperty,
                new ColorAnimation(Color.FromRgb(128,177,255),Color.FromRgb(59,60,64),TimeSpan.FromMilliseconds(240)){FillBehavior=FillBehavior.Stop});
        }
    }
    void ShowCard(int id,D.Rectangle slot,D.Rectangle area){
        bool reuse=shown==id&&displayed==ui.V&&cardDpi==dpi;
        if(fly==null)MakeWindow();
        bool entering=shown==0;
        if(shown!=id){
            ui.Highlight(id);
            if(ui.Follow&&inline!=null)PositionChanged();
        }
        var sc=fly.Content as ScrollViewer;
        var content=reuse?(Border)(sc==null?fly.Content:sc.Content):ui.Flyout(id);
        if(!reuse){
            content.Measure(new Size(Dashboard.FlyWidth,double.PositiveInfinity));
            naturalHeight=(int)Math.Ceiling((Math.Ceiling(content.DesiredSize.Height)+1)*dpi);
            cardDpi=dpi;
        }
        int width=(int)Math.Ceiling(Dashboard.FlyWidth*dpi),height=naturalHeight;
        var bounds=HoverState.Place(slot,area,width,height,dpi);
        if(bounds.Height<height){
            if(sc==null){
                fly.Content=null;
                sc=new ScrollViewer{VerticalScrollBarVisibility=ScrollBarVisibility.Hidden,HorizontalScrollBarVisibility=ScrollBarVisibility.Disabled,CanContentScroll=false};
                fly.Content=sc;
            }
            if(sc.Content!=content){
                bool same=shown==id&&displayed!=null&&ui.V!=null&&displayed.Current!=null&&ui.V.Current!=null&&
                    displayed.Current.Id==ui.V.Current.Id&&displayed.Current.Account==ui.V.Current.Account;
                double offset=same?sc.VerticalOffset:0;
                sc.Content=content;sc.ScrollToVerticalOffset(offset);
            }
        }else if(fly.Content!=content){
            if(sc!=null)sc.Content=null;
            fly.Content=content;
        }
        focusSlot=slot;flyBounds=bounds;shown=id;displayed=ui.V;
        if(entering&&SystemParameters.ClientAreaAnimation){
            var length=new Duration(TimeSpan.FromMilliseconds(160));
            var easing=new CubicEase{EasingMode=EasingMode.EaseOut};
            content.BeginAnimation(UIElement.OpacityProperty,new DoubleAnimation(.1,1,length){EasingFunction=easing});
            var move=new TranslateTransform();content.RenderTransform=move;
            move.BeginAnimation(TranslateTransform.YProperty,new DoubleAnimation(bounds.Top<slot.Top?4:-4,0,length){EasingFunction=easing});
        }
        if(!fly.IsVisible){
            SetWindowPos(flyHandle,new IntPtr(-1),bounds.Left,bounds.Top,bounds.Width,bounds.Height,0x10);
            fly.Show();
        }
        SetWindowPos(flyHandle,new IntPtr(-1),bounds.Left,bounds.Top,bounds.Width,bounds.Height,0x10);
    }
}
}
