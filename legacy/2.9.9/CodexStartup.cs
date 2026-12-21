using System;
using System.IO;
using System.Reflection;
using System.Security.Principal;

namespace Pulse {
// Windows logs a packaged desktop launch under its stable AppUserModelID.
// Bind to that identity instead of a versioned install path or ChatGPT.exe.
internal static class CodexStartup {
    const string Name="Codex Pulse - Start with Codex";
    const string Author="Codex Pulse";
    const string AppId=DesktopRoutes.PackageFamily+"!App";
    const string Runtime="Microsoft-Windows-AppModel-Runtime/Admin";
    const string Shell="Microsoft-Windows-TWinUI/Operational";
    static readonly string Executable=Assembly.GetExecutingAssembly().Location;
    static readonly string Installed=Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),"Programs","Codex Pulse","Codex Pulse.exe");

    static dynamic Connect(){
        dynamic service=Activator.CreateInstance(Type.GetTypeFromProgID("Schedule.Service",true));
        service.Connect();return service;
    }
    static dynamic Find(dynamic folder){
        dynamic task;
        try{task=folder.GetTask(Name);}
        catch(Exception ex){
            if(ex.HResult==unchecked((int)0x80070002))return null;
            throw;
        }
        dynamic d=task.Definition;
        string path=d.Actions[1].Path;
        if((string)d.RegistrationInfo.Author!=Author||(int)d.Actions.Count!=1||
           (!string.Equals(path,Executable,StringComparison.OrdinalIgnoreCase)&&
            !string.Equals(path,Installed,StringComparison.OrdinalIgnoreCase))||
           ((string)d.Actions[1].Arguments!="--tray"&&(string)d.Actions[1].Arguments!="--with-codex"))
            throw new InvalidOperationException("同名计划任务已由其他程序使用。");
        return task;
    }
    public static bool Enabled(){
        dynamic task=Find(Connect().GetFolder("\\"));
        if(task==null||!(bool)task.Enabled)return false;
        dynamic d=task.Definition;
        return File.Exists((string)d.Actions[1].Path)&&(int)d.Triggers.Count>0&&
            (bool)d.Triggers[1].Enabled&&((string)d.Triggers[1].Subscription).Contains(AppId);
    }
    static void Event(dynamic definition,string channel,string filter){
        dynamic trigger=definition.Triggers.Create(0);
        trigger.Subscription="<QueryList><Query Id='0' Path='"+channel+"'><Select Path='"+channel+"'>"+filter+"</Select></Query></QueryList>";
        trigger.Enabled=true;
    }
    public static void Configure(bool enable){
        dynamic service=Connect(),folder=service.GetFolder("\\"),existing=Find(folder);
        if(!enable){
            if(existing!=null)folder.DeleteTask(Name,0);
            return;
        }
        string path=Executable;
        if(existing!=null&&File.Exists((string)existing.Definition.Actions[1].Path))
            path=existing.Definition.Actions[1].Path;
        dynamic d=service.NewTask(0);
        d.RegistrationInfo.Author=Author;
        d.RegistrationInfo.Description="打开 Windows 版 Codex 时，在本用户会话启动 Codex Pulse 用量仪表盘。可在仪表盘设置中解除绑定。";
        string sid=WindowsIdentity.GetCurrent().User.Value;
        d.Principal.UserId=sid;d.Principal.LogonType=3;d.Principal.RunLevel=0;
        d.Settings.DisallowStartIfOnBatteries=false;d.Settings.StopIfGoingOnBatteries=false;
        d.Settings.ExecutionTimeLimit="PT0S";d.Settings.MultipleInstances=2;
        d.Settings.Enabled=true;d.Settings.AllowDemandStart=true;
        Event(d,Runtime,"*[System[EventID=201] and EventData[Data[@Name='ApplicationName']='"+AppId+"']]");
        Event(d,Shell,"*[System[EventID=1621 and Security[@UserID='"+sid+"']] and EventData[Data[@Name='ApplicationId']='"+AppId+"' and Data[@Name='Result']='0']]");
        dynamic a=d.Actions.Create(0);
        a.Path=path;a.Arguments="--with-codex";a.WorkingDirectory=Path.GetDirectoryName(path);
        folder.RegisterTaskDefinition(Name,d,existing==null?2:4,sid,null,3,null);
        if(!Enabled())throw new InvalidOperationException("未能验证 Codex 启动任务。");
    }
}
}
