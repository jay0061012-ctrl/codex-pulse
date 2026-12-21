using System;
using System.Linq;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Automation;

namespace Pulse {
internal partial class Dashboard {
    const string Red="#FF9898", RedBg="#3C2429";
    const int PageSize=8;
    int agentFilter,agentPage;
    internal Action<ModelChoice> SetGuard=delegate{};
    static string ModeName(ModelChoice option){
        switch(option.Mode){
            case RunMode.Persistent:return "Persistent";
            case RunMode.Ultra:return "Ultra";
            case RunMode.Standard:return "标准";
            default:return "未知";
        }
    }
    static string FixedEffort(ModelChoice option){
        return option.Mode==RunMode.Persistent?"不适用":EffortName(option.Effort);
    }
    static string EffortName(string value){
        switch(value){
            case "":return "未知";
            case "xhigh":return "XHigh";
            default:return char.ToUpperInvariant(value[0])+value.Substring(1);
        }
    }
    static string ChoiceLabel(ModelChoice option){
        string name=option.Model==""?"型号未知":Model(option.Model);
        string mode=option.Mode==RunMode.Unknown&&option.Effort!=""?"":"  ·  "+ModeName(option);
        return name+mode+(option.Effort!=""?"  ·  "+FixedEffort(option):"");
    }
    static string RouteTone(RouteCheck check){return check.Alert?Red:check.Turn.Change!=null?Amber:check.Verified?Green:Dim;}
    static string Summary(View v,int pending){
        var main=v.MainRoute;
        if(main!=null&&main.Alert)return main.Status;
        int issues=v.Agents.Count(x=>x.Check.Alert&&(x.Current||x.Running));
        if(issues>0)return issues+" 个子代理有差异";
        if(v.FingerprintChanged)return main!=null&&main.Turn.Change!=null?"后端指纹变化":"子代理指纹变化";
        if(v.PreferenceDiffers)return "预检 · 固定值不同";
        if(pending>0)return pending+" 个子代理待核对";
        return main==null?"等待对话":main.Status;
    }
    static string Difference(RouteCheck check){
        if(check.Turn.Redirected){
            var t=check.Turn;
            return t.From.Model!=""&&t.To.Model!=""?Model(t.From.Model)+"  →  "+Model(t.To.Model):"本轮记录了路由变更";
        }
        var a=check.Target;
        var b=check.ModelDifference;
        var mode=check.ModeDifference;
        var e=check.EffortDifference;
        var lines=new System.Collections.Generic.List<string>();
        if(b.Known)lines.Add("模型  "+(a.Model==""?Model(check.Turn.FirstReply.Model):Model(a.Model))+"  →  "+Model(b.Model));
        if(mode.Known)lines.Add("模式  "+ChangeMode(a)+"  →  "+ChangeMode(mode));
        if(e.Known)lines.Add("强度  "+FixedEffort(a)+"  →  "+FixedEffort(e));
        return string.Join("\n",lines);
    }
    static string ChangeMode(ModelChoice choice){
        return choice.Mode==RunMode.Unknown&&choice.Effort!=""?"固定强度 "+FixedEffort(choice):ModeName(choice);
    }
    internal static string NoticeText(View v){
        AgentRoute agent;
        var check=v.PrimaryIssue(out agent);
        if(check!=null){
            string who=agent==null?"主会话":"子代理 "+agent.Name;
            if(check.Alert)return who+" · "+check.Status+"\n"+Difference(check);
            var change=check.Turn.Change;
            return who+" · "+Model(change.Model)+"\n"+change.From+"  →  "+change.To;
        }
        return v.PreferenceDiffers?"全局固定值 "+ChoiceLabel(v.Guard)+"\n当前选择 "+ChoiceLabel(v.Picker):"";
    }
    internal static Border NoticeCard(View v){
        bool alert=v.Alert,stamp=!alert&&v.FingerprintChanged;
        string tone=alert?Red:Amber;
        string title=alert?"路由检测":stamp?"后端指纹变化":"发送前提醒";
        var hint=Txt(alert?"悬停叹号查看模型路由":stamp?"无法据此判断是否换模":"当前选择与固定值不同",12,Sub);
        return Box(Col(Pair(Row(Icon(alert||stamp?"warning":"target",16,tone),Margin(Txt(title,14,tone,true),6)),hint),
            Margin(Note(NoticeText(v),13,Text),0,6)),Card,12,14,12,alert?"#884A52":"#795832");
    }
    FrameworkElement RoutingLink(bool hover){
        int pending=V.Agents.Count(x=>x.Pending);
        string status=Summary(V,pending);
        int total=V.Agents.Count(x=>x.Current||x.Running);
        int live=V.Agents.Count(x=>x.Running);
        string color=V.Alert?Red:V.PreferenceDiffers||V.FingerprintChanged?Amber:pending>0?Blue:V.MainRoute!=null&&V.MainRoute.Verified?Green:Sub;
        string name=hover?"模型路由":"模型路由与子代理";
        var first=Pair(Row(Icon(V.Alert?"warning":"route",16,V.Alert?Red:Blue),Margin(Txt(name,13,Text,true),6)),
            Row(Txt(status,12,color,true),hover?null:Margin(Icon("right",13,color),4)));
        var content=Col(first);
        if(hover){
            var config=V.MainRoute==null?ModelChoice.Empty:V.MainRoute.Turn.Config;
            content.Children.Add(Margin(Cells(
                Col(Txt("运行模式",12,Dim),Margin(Txt(ModeName(config),13,Text,true),0,2)),
                Col(Txt("固定思考强度",12,Dim),Margin(Txt(FixedEffort(config),13,Text,true),0,2)),
                Col(Txt("子代理运行中",12,Dim),Margin(Txt(live+" / "+total,13,Text,true),0,2))),0,8));
            return Margin(Box(content,V.Alert?RedBg:Muted,8,9,8),0,10);
        }
        return Margin(ActionBox(content,()=>Go(7),"查看模型路由与子代理",V.Alert?RedBg:Card,12,10),0,0,0,8);
    }
    static Grid Evidence(string label,string value,string tone=Text,bool persistentAlias=false){
        var right=Txt(value,12,tone,true);right.MaxWidth=202;
        string tip=persistentAlias?value+"\nPersistent 模式在请求记录中写作 disabled，固定思考强度不适用。":value;
        return Margin(Pair(Txt(label,12,Sub),Tip(right,tip)),0,3,0,3);
    }
    static Grid ConfigRow(string name,ModelChoice value,string tone=Text){
        return Evidence(name,value.Known?ChoiceLabel(value):"未读到",value.Known?tone:Dim,value.PersistentAlias);
    }
    static void AddConfiguration(StackPanel rows,string name,ModelChoice value,ModelChoice target,string difference=Red){
        rows.Children.Add(Evidence(name,value.Model==""?"未读到":Model(value.Model),
            value.Model==""?Dim:target.ModelDiffers(value)?difference:Text));
        rows.Children.Add(Evidence("运行模式",ModeName(value),
            target.ModeDiffers(value)?difference:value.Mode==RunMode.Unknown?Dim:Blue,value.PersistentAlias));
        rows.Children.Add(Evidence("固定思考强度",FixedEffort(value),
            target.EffortDiffers(value)?difference:value.Effort==""?Dim:Text));
    }
    static void AddEvidence(StackPanel rows,RouteCheck check,bool child){
        var turn=check.Turn;
        ModelChoice config=turn.Config;
        if(turn.Applied.Known&&turn.Applied.Differs(turn.Context))
            rows.Children.Add(ConfigRow("会话设置",turn.Applied));
        AddConfiguration(rows,"本轮模型",config,check.Target);
        if(turn.Update.ModeDiffers(config))rows.Children.Add(Evidence("请求模式",ChangeMode(turn.Update),Red,turn.Update.PersistentAlias));
        if(turn.Update.EffortDiffers(config))rows.Children.Add(Evidence("请求强度",FixedEffort(turn.Update),Red));
        string response=turn.Reply.Model!=""?Model(turn.Reply.Model):turn.Unlabelled>0?"型号未知":"等待响应";
        string label=child?"响应模型":"响应模型"+(turn.Responses==0?"":"  × "+turn.Responses);
        rows.Children.Add(Evidence(label,response,turn.Reply.Model==""?Dim:check.Target.ModelDiffers(turn.Reply)?Red:Text));
        string stamp=turn.Fingerprint==""?(turn.Responses+turn.Unlabelled>0?"本机记录未提供":"等待响应"):
            (turn.Compared?(turn.Change==null?"一致  ·  ":""):"首次  ·  ")+turn.Fingerprint;
        rows.Children.Add(Evidence("后端指纹",stamp,turn.Fingerprint==""?Dim:turn.Change!=null?Amber:Text));
        if(turn.Change!=null){
            var change=turn.Change;
            rows.Children.Add(Margin(Note(Local(change.At,"HH:mm:ss")+"  指纹变化  "+change.From+"  →  "+change.To,12,Amber),0,3));
        }
        if(check.Alert)rows.Children.Add(Margin(Note(Difference(check),12,Red),0,3));
        if(turn.OtherReply.Known)rows.Children.Add(Margin(Note("本轮有多种响应型号，上方显示最近一次。",12,Amber),0,3));
    }
    void RoutingDetails(StackPanel c){
        var v=V;var check=v.MainRoute;
        var source=v.Picker.Model!=""?v.Picker:check==null?ModelChoice.Empty:check.Turn.Config;
        bool guarded=v.Guard.Model!="";
        var topRows=Col(Heading("target","发送前检查",Txt(v.PreferenceDiffers?"固定值不同":guarded?"已固定":"自动核对",12,v.PreferenceDiffers?Amber:Blue)),Div(7));
        AddConfiguration(topRows,"当前模型",v.Picker,v.Guard,Amber);
        if(guarded)topRows.Children.Add(ConfigRow("全局固定值",v.Guard));
        if(v.PreferenceDiffers)topRows.Children.Add(Margin(Note("固定值仅用于发送前提醒，不影响本轮核对。",12,Amber),0,3));
        if(guarded||source.Model!=""){
            string title=guarded?"取消固定":source.Mode==RunMode.Unknown?"仅固定模型":"固定当前配置";
            var action=ActionBox(Pair(Txt(title,12,Blue,true),Icon(guarded?"close":"pin",14,Blue)),
                ()=>SetGuard(guarded?ModelChoice.Empty:source),guarded?title:title+" · "+ChoiceLabel(source),"#233045",10,7);
            if(v.PreferenceDiffers){
                string updateTitle=source.Mode==RunMode.Unknown?"仅固定当前模型":"按当前选择固定";
                var update=ActionBox(Pair(Txt(updateTitle,12,Blue,true),Icon("pin",14,Blue)),
                    ()=>SetGuard(source),updateTitle+" · "+ChoiceLabel(source),"#233045",10,7);
                topRows.Children.Add(Margin(Cells(Margin(update,0,0,3),Margin(action,3)),0,8));
            }else topRows.Children.Add(Margin(action,0,8));
            if(!guarded&&v.Picker.Model=="")topRows.Children.Add(Margin(Note("当前按钮不可读，将采用本轮配置。"),0,5));
        }
        c.Children.Add(Tile(topRows));
        if(check==null){c.Children.Add(Tile(Note("等待当前对话的本机记录。")));return;}
        var rows=Col(Heading("route","主会话",Txt(check.Status,12,RouteTone(check),true)),Div(7));
        if(v.Before.Known)rows.Children.Add(ConfigRow("发送前快照",v.Before));
        AddEvidence(rows,check,false);
        if(check.Turn.Change==null&&v.Current.PreviousChange!=null){
            var change=v.Current.PreviousChange;
            rows.Children.Add(Margin(Note("此前指纹变化  "+Local(change.At,"MM/dd HH:mm:ss")+"  ·  "+Model(change.Model)+
                "\n"+change.From+"  →  "+change.To,12,Sub),0,6));
        }
        if(v.Current.PreviousIssue!=null){
            var old=new RouteCheck(v.Current.PreviousIssue,ModelChoice.Empty);
            rows.Children.Add(Margin(Note("此前差异  "+Local(old.Turn.Started,"MM/dd HH:mm")+"  ·  "+Difference(old),12,Amber),0,6));
        }
        c.Children.Add(Tile(rows));
        AddAgents(c);
        c.Children.Add(Margin(Note("型号按本机记录核对，模式和强度来自配置。后端指纹只反映配置，无法独立验证模型身份或阻止改派。"),4,2,4,10));
    }
    Button FilterButton(int index,string label){
        bool active=agentFilter==index;
        var text=Txt(label,12,active?Blue:Sub,true);text.HorizontalAlignment=HorizontalAlignment.Center;
        var b=ActionBox(text,()=>{agentFilter=index;agentPage=0;Render(V);},"子代理筛选 · "+label,active?"#28364B":Card,2,6);
        if(active)AutomationProperties.SetItemStatus(b,"已选择");
        return b;
    }
    void AddAgents(StackPanel c){
        var list=V.Agents;
        int live=list.Count(x=>x.Running),current=list.Count(x=>x.Current||x.Running),alerts=list.Count(x=>x.Check.HasDifference);
        int pending=list.Count(x=>x.Pending);
        var agents=Col(Heading("chat","子代理",Txt(live+" 个运行中",12,live>0?Green:Dim)),
            Margin(Cells(FilterButton(0,"本轮 "+current),FilterButton(1,"全部 "+list.Count),
                FilterButton(3,"待核对 "+pending),FilterButton(2,"差异 "+alerts)),0,10));
        var filtered=list.Where(x=>agentFilter==1||(agentFilter==0&&(x.Current||x.Running))||
            (agentFilter==2&&x.Check.HasDifference)||(agentFilter==3&&x.Pending)).ToList();
        int pages=(filtered.Count+PageSize-1)/PageSize;
        agentPage=Math.Max(0,Math.Min(agentPage,pages-1));
        if(pages>1){
            var prev=More("上一页",()=>{agentPage=Math.Max(0,agentPage-1);Render(V);},"上一页子代理");
            var next=More("下一页",()=>{agentPage=Math.Min(pages-1,agentPage+1);Render(V);},"下一页子代理");
            prev.IsEnabled=agentPage>0;next.IsEnabled=agentPage<pages-1;
            if(!prev.IsEnabled)prev.Opacity=.4;if(!next.IsEnabled)next.Opacity=.4;
            agents.Children.Add(Margin(Pair(Txt("第 "+(agentPage+1)+" / "+pages+" 页",12,Dim),Row(prev,Margin(next,8))),0,6));
        }
        if(filtered.Count==0)agents.Children.Add(Margin(Note(agentFilter==2?"没有检测到差异。":agentFilter==3?"本轮没有待核对的子代理。":agentFilter==0&&list.Count>0?"本轮暂无子代理，可在「全部」查看之前的任务。":"暂无子代理记录。"),0,10));
        foreach(var agent in filtered.Skip(agentPage*PageSize).Take(PageSize)){
            var a=agent.Check;
            agents.Children.Add(Div(8));
            var title=Tip(Txt(agent.Name,13,Text,true),agent.Path+"\n"+agent.Id);
            var label=Txt(agent.State+"  ·  "+a.Status,12,RouteTone(a));
            agents.Children.Add(Margin(Pair(title,Margin(label,5)),0,0,0,3));
            agents.Children.Add(ConfigRow(agent.Resumed?"首次派发":"派发配置",agent.Dispatch));
            AddEvidence(agents,a,true);
        }
        c.Children.Add(Tile(agents));
    }
}
}
