using System;
using System.IO;
using System.Collections.Generic;
using System.Linq;
using System.Text.RegularExpressions;
using Map = System.Collections.Generic.Dictionary<string, object>;

namespace Pulse {
// This is a configuration. The per-response usage event supplies a model
// name but does not attest to the amount of reasoning performed.
internal sealed class ModelChoice {
    internal readonly string Model,Effort;
    internal readonly bool PersistentAlias;
    static readonly Regex Slug=new Regex(@"^[a-z0-9][a-z0-9_./:+-]{0,95}$",RegexOptions.CultureInvariant);
    internal static readonly ModelChoice Empty=new ModelChoice("","");
    static readonly Regex PickerLabel=new Regex(
        @"^\s*(gpt-\d+(?:\.\d+)*(?:-[a-z0-9.]+)*)(?:\s+(astra|sol|terra|luna|codex))?(?:[\s·•|/]+(low|medium|high|xhigh|extra[\s-]*high|max|ultra|persistent|minimal|none|低|中|高|极高|最高))?\s*$",
        RegexOptions.IgnoreCase|RegexOptions.CultureInvariant);
    internal ModelChoice(string model,string effort):this(model,effort,false){}
    ModelChoice(string model,string effort,bool request){
        Model=Safe(model);Effort=Safe(effort);
        // Codex ModelInfo::resolve_reasoning_effort keeps "persistent" in
        // settings but emits "disabled" in resolved Responses API fields.
        PersistentAlias=request&&Effort=="disabled";
        if(PersistentAlias)Effort="persistent";
    }
    internal static ModelChoice FromRequest(string model,string effort){
        return new ModelChoice(model,effort,true);
    }
    static string Safe(string s){
        s=(s??"").Trim().ToLowerInvariant();
        return Slug.IsMatch(s)?s:"";
    }
    internal bool Known { get{return Model!=""||Effort!="";} }
    internal bool Same(ModelChoice b){return b!=null&&Model==b.Model&&Effort==b.Effort;}
    internal bool ModelDiffers(ModelChoice b){return Model!=""&&b.Model!=""&&Model!=b.Model;}
    internal bool EffortDiffers(ModelChoice b){return Effort!=""&&b.Effort!=""&&Effort!=b.Effort;}
    internal ModelChoice WithFallback(ModelChoice b){
        if((Model!=""||b.Model=="")&&(Effort!=""||b.Effort==""))return this;
        return new ModelChoice(Model!=""?Model:b.Model,Effort!=""?Effort:b.Effort);
    }
    // Only accept complete, recognized labels from the model picker itself.
    internal static ModelChoice ParsePicker(string label){
        if(string.IsNullOrEmpty(label)||label.Length>100)return Empty;
        var m=PickerLabel.Match(label);
        if(!m.Success)return Empty;
        string effort=m.Groups[3].Value.ToLowerInvariant();
        if(effort.StartsWith("extra",StringComparison.Ordinal)||effort=="极高")effort="xhigh";
        if(effort=="低")effort="low";else if(effort=="中")effort="medium";
        else if(effort=="高")effort="high";else if(effort=="最高")effort="max";
        return new ModelChoice(m.Groups[1].Value+(m.Groups[2].Success?"-"+m.Groups[2].Value:""),effort);
    }
}

// The first response remains available if a later response switches back.
// A fresh task always gets a fresh record, including on a reused agent.
internal sealed class TurnRoute {
    internal string Id="",Root="";
    internal long Started,LastReplyAt;
    internal ModelChoice Applied=ModelChoice.Empty,Context=ModelChoice.Empty,Update=ModelChoice.Empty,Reply=ModelChoice.Empty;
    internal ModelChoice FirstReply=ModelChoice.Empty,OtherReply=ModelChoice.Empty,Prior=ModelChoice.Empty;
    internal ModelChoice From=ModelChoice.Empty,To=ModelChoice.Empty;
    internal bool Redirected;
    internal int Responses,Unlabelled;
    internal ModelChoice Config {get{return Context.WithFallback(Applied).WithFallback(Update);}}
    internal TurnRoute Copy(){return (TurnRoute)MemberwiseClone();}
    internal void Configure(ModelChoice value,bool context){
        ModelChoice old=context?Context:Applied;
        if(!Prior.Known&&(old.ModelDiffers(value)||old.EffortDiffers(value)))Prior=old;
        if(context)Context=value.WithFallback(old);else Applied=value.WithFallback(old);
    }
    internal void Response(string model,long at){
        LastReplyAt=at;
        Reply=new ModelChoice(model,"");
        if(Reply.Model==""){Unlabelled++;return;}
        Responses++;
        if(FirstReply.Model=="")FirstReply=Reply;
        else if(FirstReply.ModelDiffers(Reply)&&!OtherReply.Known)OtherReply=Reply;
    }
}

internal sealed class RouteCheck {
    internal readonly TurnRoute Turn;
    internal readonly ModelChoice Target;
    internal ModelChoice ModelDifference=ModelChoice.Empty,EffortDifference=ModelChoice.Empty;
    internal bool Alert {get{return Turn.Redirected||ModelDifference.Known||EffortDifference.Known;}}
    internal bool Verified {get{return !Alert&&Target.Model!=""&&Turn.Reply.Model!=""&&Turn.Unlabelled==0;}}
    internal string Status {get{
        if(Turn.Redirected)return "已改路由";
        if(ModelDifference.Known)return EffortDifference.Known?"模型与档位不符":"模型不符";
        if(EffortDifference.Known)return "档位不符";
        if(Verified)return "模型一致";
        if(Turn.Unlabelled>0)return "响应缺少型号";
        if(Turn.Reply.Model!="")return "缺少预期型号";
        return "待核对响应";
    }}
    // The child's dispatch, or an explicit main-model preference, has
    // priority over the settings written by the executing thread.
    internal RouteCheck(TurnRoute turn,ModelChoice expected,ModelChoice before=null){
        Turn=turn;before=before??ModelChoice.Empty;
        Target=expected.WithFallback(before).WithFallback(turn.Applied).WithFallback(turn.Context).WithFallback(turn.From);
        Check(before);Check(turn.Applied);Check(turn.Context);Check(turn.Update);Check(turn.Prior);
        Check(turn.FirstReply);Check(turn.OtherReply);Check(turn.Reply);Check(turn.To);
        if(!ModelDifference.Known&&turn.OtherReply.Known)ModelDifference=turn.OtherReply;
    }
    void Check(ModelChoice actual){
        if(!ModelDifference.Known&&Target.ModelDiffers(actual))ModelDifference=actual;
        if(!EffortDifference.Known&&Target.EffortDiffers(actual))EffortDifference=actual;
    }
}

internal sealed class AgentDispatch {
    internal string Id="",Path="",ParentTurn="",End="";
    internal long Start,Finished,FirstEnd;
    internal ModelChoice Expected=ModelChoice.Empty;
}
internal sealed class AgentRoute {
    internal string Id,Path,State;
    internal bool Current,Running,Resumed;
    internal long At;
    internal int Depth;
    internal ModelChoice Dispatch;
    internal RouteCheck Check;
    internal string Name {get{return Path!=""?Path.Replace("/root/",""):Id.Substring(0,Math.Min(12,Id.Length));}}
}

internal partial class Log {
    internal string ParentId="",AgentPath="",EndState="";
    internal TurnRoute Route=new TurnRoute();
    internal TurnRoute PreviousIssue;
    internal Dictionary<string,AgentDispatch> Dispatches=new Dictionary<string,AgentDispatch>();
    ModelChoice pendingSettings=ModelChoice.Empty;
    internal long HistoryLines,LineNumber;
    internal void BeginRoute(string s,int p,long at){
        if(new RouteCheck(Route,ModelChoice.Empty).Alert)PreviousIssue=Route;
        Route=new TurnRoute{Id=Json.Field(s,"turn_id",p),Root=Json.Field(s,"root_turn_id",p),Started=at,Applied=pendingSettings};
        pendingSettings=ModelChoice.Empty;EndState="";
    }
    internal void ApplySettings(Map payload){
        if(payload.S("thread_id")!=Id)return;
        var data=payload.Obj("thread_settings");
        var choice=new ModelChoice(data.S("model"),data.S("reasoning_effort"));
        if(!choice.Known)return;
        if(!Running){pendingSettings=choice;return;}
        Route.Configure(choice,false);
        Identify(choice.Model);Effort=Route.Config.Effort;
    }
    internal void Activity(Map payload,long at){
        Map item=payload.Obj("item");
        string id=item.S("agent_thread_id"),kind=item.S("kind");
        if(id==""||id==Id||id==ParentId||payload.S("thread_id")!=Id)return;
        if(kind=="started"){
            Dispatches[id]=new AgentDispatch{Id=id,Path=item.S("agent_path"),ParentTurn=payload.S("turn_id"),Start=at,
                Expected=ModelChoice.FromRequest(item.S("model"),item.S("reasoning_effort"))};
        }else{
            // An "interacted" item can point back to the parent or a peer.
            AgentDispatch entry;
            if(!Dispatches.TryGetValue(id,out entry))return;
            if(kind=="completed"||kind=="failed"||kind=="interrupted"||kind=="cancelled"){
                entry.Finished=at;if(entry.FirstEnd==0)entry.FirstEnd=at;
                entry.End=kind=="completed"?"已完成":kind=="failed"?"失败":"已中断";
            }
        }
    }
    internal bool Belongs(string turn){return turn==""||Route.Id==""||turn==Route.Id;}
}

internal partial class View {
    internal List<AgentRoute> Agents=new List<AgentRoute>();
    internal ModelChoice Picker=ModelChoice.Empty,Before=ModelChoice.Empty,Guard=ModelChoice.Empty;
    internal long GuardSince;
    internal bool PickerAlert {get{return Guard.ModelDiffers(Picker)||Guard.EffortDiffers(Picker);}}
    internal RouteCheck MainRoute {get{
        if(Current==null)return null;
        var t=Current.Route;
        return new RouteCheck(t,t.Started>=GuardSince?Guard:ModelChoice.Empty,Before);
    }}
    internal bool Alert {get{return PickerAlert||(Current!=null&&MainRoute.Alert)||Agents.Any(x=>x.Check.Alert&&(x.Current||x.Running));}}
    internal void CollectAgents(Log root,IEnumerable<Log> records,long now){
        var children=records.Where(x=>x.Child&&x.Account==root.Account&&x.Id!="")
            .GroupBy(x=>x.Id).ToDictionary(g=>g.Key,g=>g.OrderByDescending(x=>x.At).First());
        var links=children.Values.ToLookup(x=>x.ParentId);
        var seen=new HashSet<string>{root.Id};
        var queue=new Queue<Tuple<Log,int,bool>>();
        queue.Enqueue(Tuple.Create(root,0,true));
        while(queue.Count>0){
            var node=queue.Dequeue();var parent=node.Item1;
            foreach(string id in parent.Dispatches.Keys.Concat(links[parent.Id].Select(x=>x.Id))){
                Log child;children.TryGetValue(id,out child);
                if(child!=null&&child.ParentId!=""&&child.ParentId!=parent.Id)continue;
                if(!seen.Add(id))continue;
                AgentDispatch link;parent.Dispatches.TryGetValue(id,out link);
                bool reused=child!=null&&link!=null&&link.FirstEnd>0&&child.Started>link.FirstEnd;
                bool pending=child==null||link!=null&&child.At+1000<link.Start;
                TurnRoute turn=pending?new TurnRoute():child.Route.Copy();
                var expected=link==null?ModelChoice.Empty:link.Expected;
                var path=child==null?"":child.AgentPath;
                if(path==""&&link!=null)path=link.Path;
                bool current=root.Route.Id!=""&&(turn.Root!=""?turn.Root==root.Route.Id:
                    node.Item3&&link!=null&&link.ParentTurn==parent.Route.Id);
                long at=Math.Max(child==null?0:child.At,link==null?0:Math.Max(link.Start,link.Finished));
                string end=pending?"":child.EndState;
                if(end==""&&link!=null&&(!reused||child.Started<=link.Finished))end=link.End;
                bool fresh=at>0&&now-at<900000;
                bool running=end==""&&fresh&&!pending&&child.Running;
                var row=new AgentRoute{Id=id,Path=path,Depth=node.Item2+1,Current=current,Running=running,Resumed=reused,At=at,
                    Dispatch=expected,Check=new RouteCheck(turn,expected),
                    State=end!=""?end:running?"运行中":fresh&&pending?"已派发":"状态未明"};
                Agents.Add(row);
                if(child!=null)queue.Enqueue(Tuple.Create(child,row.Depth,current));
            }
        }
        Agents=Agents.OrderByDescending(x=>x.Check.Alert&&(x.Current||x.Running)).ThenByDescending(x=>x.Running)
            .ThenByDescending(x=>x.Current).ThenByDescending(x=>x.State=="已派发").ThenByDescending(x=>x.At).ThenBy(x=>x.Path).ToList();
    }
}

// UI samples expire quickly and never cross a window or a conversation.
// A selection made while a task is running belongs to a future task.
internal sealed class PickerHistory {
    internal sealed class Reading {
        internal long At;
        internal ModelChoice Choice;
    }
    readonly Queue<Reading> samples=new Queue<Reading>();
    readonly Dictionary<string,Reading> frozen=new Dictionary<string,Reading>();
    long lastDraftSample;
    internal void Reset(){samples.Clear();lastDraftSample=0;}
    internal void Navigate(bool fromDraft){
        if(fromDraft&&samples.Count>0)lastDraftSample=samples.Last().At;
        else Reset();
    }
    internal void Add(Reading sample){
        if(sample==null||sample.Choice.Model=="")return;
        if(samples.Count>0&&samples.Last().At>=sample.At)return;
        samples.Enqueue(sample);
        while(samples.Count>32||sample.At-samples.Peek().At>5000)samples.Dequeue();
    }
    internal ModelChoice Before(string key,long started,bool firstTurn=false){
        if(started<=0)return ModelChoice.Empty;
        Reading seen;
        if(frozen.TryGetValue(key,out seen)&&seen.At==started)return seen.Choice;
        var reading=samples.LastOrDefault(x=>x.At<started&&started-x.At<=3000&&(firstTurn||x.At>lastDraftSample));
        if(reading==null)return ModelChoice.Empty;
        if(frozen.Count>=256)frozen.Remove(frozen.OrderBy(x=>x.Value.At).First().Key);
        frozen[key]=new Reading{At=started,Choice=reading.Choice};
        return reading.Choice;
    }
}

internal sealed class RouteGuard {
    internal ModelChoice Choice=ModelChoice.Empty;
    internal long Since;
    internal void Load(string path){
        if(!File.Exists(path))return;
        string[] lines=File.ReadAllLines(path);
        long at;
        if(lines.Length!=3||!long.TryParse(lines[2],out at)||at<1)return;
        var value=new ModelChoice(lines[0],lines[1]);
        if(value.Model!=""){Choice=value;Since=at;}
    }
    internal void Save(string path,ModelChoice choice,long now){
        if(choice.Model=="")File.Delete(path);
        else{
            Directory.CreateDirectory(Path.GetDirectoryName(path));
            File.WriteAllLines(path,new[]{choice.Model,choice.Effort,now.ToString()});
        }
        Choice=choice;Since=choice.Model==""?0:now;
    }
}
}
