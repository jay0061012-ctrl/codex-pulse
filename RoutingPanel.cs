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
    static string EffortName(string value){
        switch(value){
            case "":return "未知";
            case "xhigh":return "XHigh";
            default:return char.ToUpperInvariant(value[0])+value.Substring(1);
        }
    }
    static string ChoiceLabel(ModelChoice option){
        string name=option.Model==""?"型号未知":Model(option.Model);
        return name+"  ·  "+EffortName(option.Effort);
    }
    static string RouteTone(RouteCheck check){return check.Alert?Red:check.Verified?Green:Dim;}
    static string Summary(View v){
        if(v.PickerAlert)return "选择与固定值不符";
        if(v.Current==null)return "等待对话";
        var main=v.MainRoute;
        if(main.Alert)return main.Status;
        int issues=v.Agents.Count(x=>x.Check.Alert&&(x.Current||x.Running));
        if(issues>0)return issues+" 个子代理有差异";
        return main.Status;
    }
    static string Difference(RouteCheck check){
        if(check.Turn.Redirected){
            var t=check.Turn;
            return t.From.Model!=""&&t.To.Model!=""?Model(t.From.Model)+"  →  "+Model(t.To.Model):"本轮记录了路由变更";
        }
        var a=check.Target;
        var b=check.ModelDifference;
        var e=check.EffortDifference;
        string m=b.Known?(a.Model==""?Model(check.Turn.FirstReply.Model):Model(a.Model))+"  →  "+Model(b.Model):"";
        string f=e.Known?EffortName(a.Effort)+"  →  "+EffortName(e.Effort):"";
        return m+(m!=""&&f!=""?"  ·  ":"")+f;
    }
    internal static string NoticeText(View v){
        if(v.PickerAlert)return "固定为 "+ChoiceLabel(v.Guard)+"\n当前选择 "+ChoiceLabel(v.Picker);
        var check=v.MainRoute;
        if(check!=null&&check.Alert)return "主会话 · "+check.Status+"\n"+Difference(check);
        var agent=v.Agents.FirstOrDefault(x=>x.Check.Alert&&(x.Current||x.Running));
        if(agent==null)return "";
        return "子代理 "+agent.Name+" · "+agent.Check.Status+"\n"+Difference(agent.Check);
    }
    internal static Border NoticeCard(View v){
        var hint=Txt("悬停叹号查看模型路由",12,Sub);
        return Box(Col(Pair(Row(Icon("warning",16,Red),Margin(Txt("路由检测",14,Red,true),6)),hint),
            Margin(Note(NoticeText(v),13,Text),0,6)),Card,12,14,12,"#884A52");
    }
    Border RoutingLink(bool hover){
        string status=Summary(V);
        int total=V.Agents.Count(x=>x.Current||x.Running);
        int live=V.Agents.Count(x=>x.Running);
        string color=V.Alert?Red:V.MainRoute!=null&&V.MainRoute.Verified?Green:Sub;
        string name=hover?"模型路由":"模型路由与子代理";
        var first=Pair(Row(Icon(V.Alert?"warning":"route",16,V.Alert?Red:Blue),Margin(Txt(name,13,Text,true),6)),
            Row(Txt(status,12,color,true),Margin(Icon("right",13,color),4)));
        var content=Col(first);
        if(hover){
            var t=V.MainRoute;
            string effort=t==null?"未知":EffortName(t.Turn.Config.Effort);
            content.Children.Add(Margin(Pair(Txt("思考强度  "+effort,12,Sub),
                Txt("子代理  "+live+" / "+total+" 运行中",12,Sub)),0,5));
        }
        var link=ActionBox(content,()=>{if(hover)Details(7);else Go(7);},"查看模型路由与子代理",
            V.Alert?RedBg:hover?Muted:Card,hover?9:12,hover?8:10);
        if(hover)link.ToolTip=null;
        return Margin(link,0,hover?10:0,0,hover?0:8);
    }
    static Grid Evidence(string label,string value,string tone=Text,bool persistentAlias=false){
        var right=Txt(value,12,tone,true);right.MaxWidth=202;
        string tip=persistentAlias?value+"\nCodex 将 Persistent 档写为请求参数 disabled。":value;
        return Margin(Pair(Txt(label,12,Sub),Tip(right,tip)),0,3,0,3);
    }
    static Grid ConfigRow(string name,ModelChoice value,string tone=Text,bool persistentAlias=false){
        return Evidence(name,value.Known?ChoiceLabel(value):"未读到",value.Known?tone:Dim,value.PersistentAlias||persistentAlias);
    }
    static void AddEvidence(StackPanel rows,RouteCheck check,bool child){
        var turn=check.Turn;
        ModelChoice config=turn.Config;
        if(turn.Applied.Known&&(turn.Applied.ModelDiffers(turn.Context)||turn.Applied.EffortDiffers(turn.Context)))
            rows.Children.Add(ConfigRow("会话设置",turn.Applied));
        rows.Children.Add(ConfigRow("本轮配置",config,check.Target.ModelDiffers(config)||check.Target.EffortDiffers(config)?Red:Text,
            turn.Update.PersistentAlias&&config.Effort=="persistent"));
        if(turn.Update.EffortDiffers(config))rows.Children.Add(Evidence("配置更新",EffortName(turn.Update.Effort),Red,turn.Update.PersistentAlias));
        string response=turn.Reply.Model!=""?Model(turn.Reply.Model):turn.Unlabelled>0?"型号未知":"等待响应";
        string label=child?"响应模型":"响应模型"+(turn.Responses==0?"":"  × "+turn.Responses);
        rows.Children.Add(Evidence(label,response,turn.Reply.Model==""?Dim:check.Target.ModelDiffers(turn.Reply)?Red:Text));
        if(check.Alert)rows.Children.Add(Margin(Note(Difference(check),12,Red),0,3));
        if(turn.OtherReply.Known)rows.Children.Add(Margin(Note("本轮有多种响应型号，上方显示最近一次。",12,Amber),0,3));
    }
    void RoutingDetails(StackPanel c){
        var v=V;var check=v.MainRoute;
        var source=v.Picker.Model!=""?v.Picker:check==null?ModelChoice.Empty:check.Turn.Config;
        bool guarded=v.Guard.Model!="";
        var topRows=Col(Heading("target","发送前检查",Txt(guarded?"已固定":"自动核对",12,v.PickerAlert?Red:Blue)),Div(7),
            ConfigRow("当前按钮",v.Picker,v.PickerAlert?Red:Text));
        if(guarded)topRows.Children.Add(ConfigRow("固定值",v.Guard));
        if(v.PickerAlert)topRows.Children.Add(Margin(Note("当前选择与固定值不同，请在发送前确认。",12,Red),0,3));
        if(guarded||source.Model!=""){
            string title=guarded?"取消固定":source.Effort==""?"固定主模型":"固定主模型与档位";
            var action=ActionBox(Pair(Txt(title,12,Blue,true),Icon(guarded?"close":"pin",14,Blue)),
                ()=>SetGuard(guarded?ModelChoice.Empty:source),guarded?"取消固定主模型与档位":"固定主模型与档位 · "+ChoiceLabel(source),"#233045",10,7);
            topRows.Children.Add(Margin(action,0,8));
            if(!guarded&&v.Picker.Model=="")topRows.Children.Add(Margin(Note("当前按钮不可读，将采用本轮配置。"),0,5));
        }
        c.Children.Add(Tile(topRows));
        if(check==null){c.Children.Add(Tile(Note("等待当前对话的本机记录。")));return;}
        var rows=Col(Heading("route","主会话",Txt(check.Status,12,RouteTone(check),true)),Div(7));
        if(v.Before.Known)rows.Children.Add(ConfigRow("发送前快照",v.Before));
        AddEvidence(rows,check,false);
        if(v.Current.PreviousIssue!=null){
            var old=new RouteCheck(v.Current.PreviousIssue,ModelChoice.Empty);
            rows.Children.Add(Margin(Note("此前差异  "+Local(old.Turn.Started,"MM/dd HH:mm")+"  ·  "+Difference(old),12,Amber),0,6));
        }
        c.Children.Add(Tile(rows));
        AddAgents(c);
        c.Children.Add(Margin(Note("按本机记录逐次核对模型。思考强度取自配置，无法验证后端算力或阻止改派。固定值仅用于本机主对话，子代理按各自派发配置核对。"),4,2,4,10));
    }
    Border FilterButton(int index,string label){
        bool active=agentFilter==index;
        var text=Txt(label,12,active?Blue:Sub,true);text.HorizontalAlignment=HorizontalAlignment.Center;
        var b=ActionBox(text,()=>{agentFilter=index;agentPage=0;Render(V);},"子代理筛选 · "+label,active?"#28364B":Card,2,6);
        if(active)AutomationProperties.SetItemStatus(b,"已选择");
        return b;
    }
    void AddAgents(StackPanel c){
        var list=V.Agents;
        int live=list.Count(x=>x.Running),current=list.Count(x=>x.Current||x.Running),alerts=list.Count(x=>x.Check.Alert);
        var agents=Col(Heading("chat","子代理",Txt(live+" 个运行中",12,live>0?Green:Dim)),
            Margin(Cells(FilterButton(0,"本轮 "+current),FilterButton(1,"全部 "+list.Count),FilterButton(2,"差异 "+alerts)),0,10));
        var filtered=list.Where(x=>agentFilter==0?x.Current||x.Running:agentFilter==1||x.Check.Alert).ToList();
        int pages=(filtered.Count+PageSize-1)/PageSize;
        agentPage=Math.Max(0,Math.Min(agentPage,pages-1));
        if(pages>1){
            var prev=More("上一页",()=>{agentPage=Math.Max(0,agentPage-1);Render(V);},"上一页子代理");
            var next=More("下一页",()=>{agentPage=Math.Min(pages-1,agentPage+1);Render(V);},"下一页子代理");
            prev.IsEnabled=agentPage>0;next.IsEnabled=agentPage<pages-1;
            if(!prev.IsEnabled)prev.Opacity=.4;if(!next.IsEnabled)next.Opacity=.4;
            agents.Children.Add(Margin(Pair(Txt("第 "+(agentPage+1)+" / "+pages+" 页",12,Dim),Row(prev,Margin(next,8))),0,6));
        }
        if(filtered.Count==0)agents.Children.Add(Margin(Note(agentFilter==2?"没有检测到差异。":agentFilter==0&&list.Count>0?"本轮暂无子代理，可在「全部」查看之前的任务。":"暂无子代理记录。"),0,10));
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
