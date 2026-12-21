using System;
using System.IO;
using System.Windows;
using System.Windows.Interop;
using System.Windows.Media;
using System.Collections.Generic;
using System.Linq;

namespace Pulse {
internal partial class Companion {
    readonly RouteGuard guard=new RouteGuard();
    readonly PickerHistory pickerHistory=new PickerHistory();
    readonly HashSet<string> announced=new HashSet<string>();
    Window notice;
    long hideNoticeAt;
    string lastPickerAlert="";
    string GuardFile{get{return Path.Combine(prefDir,"route-guard.txt");}}
    void LoadGuard(){
        try{guard.Load(GuardFile);}
        catch(IOException){}catch(UnauthorizedAccessException){}
    }
    void ChangeGuard(ModelChoice choice){
        try{
            guard.Save(GuardFile,choice,DateTimeOffset.UtcNow.ToUnixTimeMilliseconds());
            if(ui.V!=null){
                ui.V.Guard=guard.Choice;ui.V.GuardSince=guard.Since;
                ui.Render(ui.V);
            }
            dirty=true;nextPoll=DateTime.MinValue;
        }catch(Exception e){
            MessageBox.Show(win,"主模型偏好未保存。"+e.Message,AppName);
        }
    }
    // Only announce a fresh discrepancy in the visible conversation.
    // Replaying history, opening the panel or taking focus never sends input.
    void CheckNotice(View v){
        if(!v.PickerAlert)lastPickerAlert="";
        if(!v.Alert||open||inSettings||v.Manual||standalone||!HostVisible()||GetForegroundWindow()!=host){
            if(notice!=null&&notice.IsVisible)notice.Hide();
            return;
        }
        string key=host.ToInt64()+"|"+appliedRoute+"|";
        if(v.PickerAlert){
            key+=v.Picker.Model+"|"+v.Picker.Selection;
            if(key==lastPickerAlert)return;
            lastPickerAlert=key;
        }else{
            if(v.Current==null||v.Current.Id!=appliedRoute)return;
            var issue=v.Agents.FirstOrDefault(x=>x.Check.Alert&&(x.Current||x.Running));
            long at=v.MainRoute.Alert||issue==null?v.Current.At:issue.At;
            if(DateTimeOffset.UtcNow.ToUnixTimeMilliseconds()-at>90000)return;
            key+=v.Current.Route.Started+"|"+(v.MainRoute.Alert?"main":"agent");
            if(announced.Count>=256)announced.Clear();
            if(!announced.Add(key))return;
        }
        ShowNotice(v);
    }
    void ShowNotice(View v){
        R r;
        if(!GetWindowRect(host,out r))return;
        if(notice==null){
            notice=new Window{Title="Codex Pulse · 路由提醒",WindowStyle=WindowStyle.None,ResizeMode=ResizeMode.NoResize,
                ShowInTaskbar=false,AllowsTransparency=true,Background=Brushes.Transparent,Topmost=true,
                ShowActivated=false,IsHitTestVisible=false,Left=-18000,Top=-18000,Width=328,Height=100,
                WindowStartupLocation=WindowStartupLocation.Manual};
            var handle=new WindowInteropHelper(notice).EnsureHandle();
#if WINDOW_TEST
            notice.Opacity=0;
#endif
            // WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT.
            SetStyleOf(handle,-20,new IntPtr(StyleOf(handle,-20).ToInt64()|0x080000A0L));
        }
        var card=Dashboard.NoticeCard(v);
        card.Measure(new Size(328,double.PositiveInfinity));notice.Content=card;
        var area=System.Windows.Forms.Screen.FromHandle(host).WorkingArea;
        int w=(int)Math.Ceiling(328*dpi),h=(int)Math.Ceiling((card.DesiredSize.Height+2)*dpi);
        int x=Math.Max(area.Left,Math.Min(area.Right,r.Right)-w-(int)(18*dpi));
        int y=Math.Max(area.Top,Math.Min(area.Bottom-h,r.Top+(int)(58*dpi)));
        var hwndNotice=new WindowInteropHelper(notice).Handle;
        SetWindowPos(hwndNotice,new IntPtr(-1),x,y,w,h,0x10);
        if(!notice.IsVisible)notice.Show();
        SetWindowPos(hwndNotice,new IntPtr(-1),x,y,w,h,0x10);
        hideNoticeAt=timer.ElapsedMilliseconds+7000;
    }
}
}
