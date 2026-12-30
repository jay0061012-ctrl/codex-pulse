using System;
using System.IO;
using System.Windows;
using System.Windows.Interop;
using System.Windows.Media;
using System.Collections.Generic;

namespace Pulse {
internal partial class Companion {
    readonly RouteGuard guard=new RouteGuard();
    readonly PickerHistory pickerHistory=new PickerHistory();
    readonly HashSet<string> announced=new HashSet<string>();
    Window notice;
    long hideNoticeAt;
    string lastPreference="",visibleNotice="";
    string GuardFile{get{return Path.Combine(prefDir,"route-guard.txt");}}
    void LoadGuard(){
        try{guard.Load(GuardFile);}
        catch(IOException){}catch(UnauthorizedAccessException){}
    }
    void ChangeGuard(ModelChoice choice){
        try{
            guard.Save(GuardFile,choice,DateTimeOffset.UtcNow.ToUnixTimeMilliseconds());
            if(ui.V!=null){
                ui.V.Guard=guard.Choice;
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
        bool issue=v.Alert||v.FingerprintChanged;
        // A temporary loss of the model button must not re-arm the same reminder.
        if(!v.Guard.Known||v.Picker.Same(v.Guard)||v.Guard.Selection==""&&v.Guard.Model==v.Picker.Model)lastPreference="";
        if((!issue&&!v.PreferenceDiffers)||open||inSettings||v.Manual||standalone||!HostVisible()||GetForegroundWindow()!=host){
            if(notice!=null&&notice.IsVisible)notice.Hide();
            return;
        }
        // Don't leave a stale toast on screen when the active issue changes.
        string text=Dashboard.NoticeText(v);
        if(notice!=null&&notice.IsVisible&&visibleNotice!=text)notice.Hide();
        string key=host.ToInt64()+"|"+appliedRoute+"|";
        if(!issue){
            key+=v.Guard.Model+"|"+v.Guard.Selection+"|"+v.Picker.Model+"|"+v.Picker.Selection;
            if(key==lastPreference)return;
            lastPreference=key;
        }else if(!NewRouteNotice(v,key,DateTimeOffset.UtcNow.ToUnixTimeMilliseconds()))return;
        visibleNotice=text;
        ShowNotice(v);
    }
    bool NewRouteNotice(View v,string key,long now){
        if(v.Current==null||v.Current.Id!=appliedRoute||v.Manual)return false;
        AgentRoute owner;
        var issue=v.PrimaryIssue(out owner);
        if(issue==null)return false;
        // A long-running turn may be quiet before a redirect. Conversely a
        // new token sample must not renew a stale fingerprint warning.
        long at=issue.NoticeTime(owner==null?v.Current.At:owner.At);
        if(at<=0||now-at>90000||at-now>5000)return false;
        key+=(owner==null?"main":owner.Id)+"|"+issue.Turn.Id+"|"+issue.Turn.Started+"|"+issue.Priority;
        if(issue.Turn.Redirected)key+="|"+issue.Turn.From.Model+"|"+issue.Turn.To.Model;
        if(announced.Contains(key))return false;
        if(announced.Count>=256)announced.Clear();
        return announced.Add(key);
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
        var bounds=new System.Drawing.Rectangle(x,y,w,h);
        foreach(var bar in StatusBars())bounds=ClearStatusBar(bounds,bar,area,dpi,false);
        x=bounds.X;y=bounds.Y;
        var hwndNotice=new WindowInteropHelper(notice).Handle;
        SetWindowPos(hwndNotice,new IntPtr(-1),x,y,w,h,0x10);
        if(!notice.IsVisible)notice.Show();
        SetWindowPos(hwndNotice,new IntPtr(-1),x,y,w,h,0x10);
        hideNoticeAt=timer.ElapsedMilliseconds+7000;
    }
}
}
