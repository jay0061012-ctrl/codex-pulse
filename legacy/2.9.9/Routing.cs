using System;
using System.IO;
using System.Collections.Generic;
using System.Linq;
using System.Text.RegularExpressions;
using Map = System.Collections.Generic.Dictionary<string, object>;

namespace Pulse {
internal enum RunMode { Unknown,Standard,Ultra,Persistent }

// Codex uses one selector field for fixed effort and for execution modes.
// A resolved request can report a fixed effort without identifying the mode.
internal sealed class ModelChoice {
    internal readonly string Model,Effort;
    internal readonly RunMode Mode;
    internal readonly bool PersistentAlias;
    static readonly Regex Slug=new Regex(@"^[a-z0-9][a-z0-9_./:+-]{0,95}$",RegexOptions.CultureInvariant);
    internal static readonly ModelChoice Empty=new ModelChoice("","");
    static readonly Regex PickerLabel=new Regex(
        @"^\s*(gpt-\d+(?:\.\d+)*(?:-[a-z0-9.]+)*)(?:\s+(astra|sol|terra|luna|codex))?(?:[\s·•|/]+(low|medium|high|xhigh|extra[\s-]*high|max|ultra|persistent|minimal|none|低|中|高|极高|最高))?\s*$",
        RegexOptions.IgnoreCase|RegexOptions.CultureInvariant);
    internal ModelChoice(string model,string effort):this(model,effort,false){}
    ModelChoice(string model,string setting,bool request){
        Model=Safe(model);setting=Safe(setting);Effort="";
        PersistentAlias=request&&setting=="disabled";
        if(PersistentAlias||setting=="persistent")Mode=RunMode.Persistent;
        else if(setting=="ultra")Mode=RunMode.Ultra;
        else if(setting=="low"||setting=="medium"||setting=="high"||setting=="xhigh"||
                setting=="max"||setting=="none"||setting=="minimal"){
            Effort=setting;
            Mode=request?RunMode.Unknown:RunMode.Standard;
        }
    }
    ModelChoice(string model,RunMode mode,string effort,bool alias){
        Model=model;Mode=mode;Effort=effort;PersistentAlias=alias;
    }
    // Preserve the existing three-line preference file. Ultra's request
    // effort is observed separately and is never pinned as a standard preset.
    internal string Selection {
        get{return Mode==RunMode.Persistent?"persistent":Mode==RunMode.Ultra?"ultra":Effort;}
    }
    internal static ModelChoice FromRequest(string model,string effort){
        return new ModelChoice(model,effort,true);
    }
    static string Safe(string s){
        s=(s??"").Trim().ToLowerInvariant();
        return Slug.IsMatch(s)?s:"";
    }
    internal bool Known { get{return Model!=""||Mode!=RunMode.Unknown||Effort!="";} }
    internal bool Same(ModelChoice b){return b!=null&&Model==b.Model&&Mode==b.Mode&&Effort==b.Effort;}
    internal bool ModelDiffers(ModelChoice b){return Model!=""&&b.Model!=""&&Model!=b.Model;}
    internal bool ModeDiffers(ModelChoice b){
        if(Mode!=RunMode.Unknown&&b.Mode!=RunMode.Unknown)return Mode!=b.Mode;
        return (Mode==RunMode.Persistent&&b.Effort!="")||(b.Mode==RunMode.Persistent&&Effort!="");
    }
    internal bool EffortDiffers(ModelChoice b){return Effort!=""&&b.Effort!=""&&Effort!=b.Effort&&!ModeDiffers(b);}
    internal bool Differs(ModelChoice b){return ModelDiffers(b)||ModeDiffers(b)||EffortDiffers(b);}
    internal ModelChoice WithFallback(ModelChoice b){
        string model=Model!=""?Model:b.Model;
        bool compatible=!ModelDiffers(b)&&!ModeDiffers(b);
        RunMode mode=Mode==RunMode.Unknown&&compatible?b.Mode:Mode;
        string effort=Effort==""&&compatible&&mode!=RunMode.Persistent?b.Effort:Effort;
        bool alias=PersistentAlias||(compatible&&b.PersistentAlias);
        if(model==Model&&mode==Mode&&effort==Effort&&alias==PersistentAlias)return this;
        return new ModelChoice(model,mode,effort,alias);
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

// A change in backend configuration is evidence about the configuration
// only. Keep the first transition even if a later response switches back.
internal sealed class FingerprintChange {
    internal readonly string Model,From,To;
    internal readonly long At;
    internal FingerprintChange(string model,string from,string to,long at){
        Model=model;From=from;To=to;At=at;
    }
}

// The first response remains available if a later response switches back.
// A fresh task always gets a fresh record, including on a reused agent.
internal sealed class TurnRoute {
    internal string Id="",Root="";
    internal long Started,LastReplyAt,RedirectAt;
    internal string Fingerprint="";
    internal bool Compared;
    internal FingerprintChange Change;
    internal ModelChoice Applied=ModelChoice.Empty,Context=ModelChoice.Empty,Update=ModelChoice.Empty,Reply=ModelChoice.Empty;
    internal ModelChoice FirstReply=ModelChoice.Empty,OtherReply=ModelChoice.Empty,Prior=ModelChoice.Empty;
    internal ModelChoice From=ModelChoice.Empty,To=ModelChoice.Empty;
    internal bool Redirected;
    internal int Responses,Unlabelled;
    internal ModelChoice Config {get{return Context.WithFallback(Applied).WithFallback(Update);}}
    internal TurnRoute Copy(){return (TurnRoute)MemberwiseClone();}
    internal void Configure(ModelChoice value,bool context){
        ModelChoice old=context?Context:Applied;
        if(!Prior.Known&&old.Differs(value))Prior=old;
        if(context)Context=value.WithFallback(old);else Applied=value.WithFallback(old);
    }
    internal void Response(string model,long at){
        LastReplyAt=at;
        Fingerprint="";Compared=false;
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
    internal ModelChoice ModelDifference=ModelChoice.Empty,ModeDifference=ModelChoice.Empty,EffortDifference=ModelChoice.Empty;
    internal bool Alert {get{return Turn.Redirected||ModelDifference.Known||ModeDifference.Known||EffortDifference.Known;}}
    internal bool HasDifference {get{return Alert||Turn.Change!=null;}}
    internal int Priority {get{return Turn.Redirected?4:ModelDifference.Known?3:Alert?2:Turn.Change!=null?1:0;}}
    internal long NoticeTime(long fallback){
        if(Turn.Redirected)return Turn.RedirectAt;
        if(!Alert&&Turn.Change!=null)return Turn.Change.At;
        return fallback;
    }
    internal bool Verified {get{return !Alert&&Target.Model!=""&&Turn.Reply.Model!=""&&Turn.Unlabelled==0;}}
    internal string Status {get{
        if(Turn.Redirected)return "已改路由";
        if(ModeDifference.Known&&EffortDifference.Known)return ModelDifference.Known?"多项配置不符":"模式与强度不符";
        if(ModeDifference.Known)return ModelDifference.Known?"模型与模式不符":"模式不符";
        if(EffortDifference.Known)return ModelDifference.Known?"模型与强度不符":"强度不符";
        if(ModelDifference.Known)return "模型不符";
        if(Turn.Change!=null)return "指纹变化";
        if(Verified)return "记录型号一致";
        if(Turn.Unlabelled>0)return "响应缺少型号";
        if(Turn.Reply.Model!="")return "缺少预期型号";
        return "待核对响应";
    }}
    // Only a snapshot for this turn or this child's dispatch is evidence
    // of the requested configuration. A global preference is advisory.
    internal RouteCheck(TurnRoute turn,ModelChoice expected){
        Turn=turn;
        Target=expected.WithFallback(turn.Applied).WithFallback(turn.Context).WithFallback(turn.From);
        Check(turn.Applied);Check(turn.Context);Check(turn.Update);Check(turn.Prior);
        Check(turn.FirstReply);Check(turn.OtherReply);Check(turn.Reply);Check(turn.To);
        if(!ModelDifference.Known&&turn.OtherReply.Known)ModelDifference=turn.OtherReply;
    }
    void Check(ModelChoice actual){
        if(!ModelDifference.Known&&Target.ModelDiffers(actual))ModelDifference=actual;
        if(!ModeDifference.Known&&Target.ModeDiffers(actual))ModeDifference=actual;
        if(!EffortDifference.Known&&Target.EffortDiffers(actual))EffortDifference=actual;
    }
}

internal sealed class AgentDispatch {
    internal string Id="",Path="",ParentTurn="",End="";
    internal long Start,Finished,FirstEnd;
    internal ModelChoice Expected=ModelChoice.Empty;
}
internal sealed class AgentRoute {
    internal string Id,Path,State,FilePath;
    internal bool Current,Running,Resumed;
    internal long At;
    internal int Depth;
    internal ModelChoice Dispatch;
    internal RouteCheck Check;
    internal bool Pending {get{return (Current||Running)&&!Check.HasDifference&&!Check.Verified;}}
    internal string Name {get{return Path!=""?Path.Replace("/root/",""):Id.Substring(0,Math.Min(12,Id.Length));}}
}

internal partial class Log {
    internal string ParentId="",AgentPath="",EndState="";
    internal TurnRoute Route=new TurnRoute();
    internal TurnRoute PreviousIssue;
    internal FingerprintChange PreviousChange;
    string lastFingerprint="",fingerprintModel="";
    static readonly Regex StampFormat=new Regex(@"\A[A-Za-z0-9][A-Za-z0-9_.:-]{0,95}\z",RegexOptions.CultureInvariant);
    internal void RecordResponse(Map data,long at){
        Route.Response(data.S("model"),at);
        string model=Route.Reply.Model;
        // Only an attributed, deduplicated usage record can supply a stamp.
        // Do not scan arbitrary message text or synthesize one from the model.
        if(model==""||Id==""||Route.Id==""||data.S("response_id")==""||
            data.S("thread_id")!=Id||data.S("turn_id")!=Route.Id)return;
        if(model!=fingerprintModel){lastFingerprint="";fingerprintModel=model;}
        string stamp=data.S("system_fingerprint");
        if(stamp==""||stamp.Length>96||!StampFormat.IsMatch(stamp))return;
        Route.Fingerprint=stamp;
        Route.Compared=lastFingerprint!="";
        if(Route.Compared&&stamp!=lastFingerprint&&Route.Change==null)
            Route.Change=new FingerprintChange(model,lastFingerprint,stamp,at);
        lastFingerprint=stamp;
    }
    internal Dictionary<string,AgentDispatch> Dispatches=new Dictionary<string,AgentDispatch>();
    ModelChoice pendingSettings=ModelChoice.Empty;
    internal long HistoryLines,LineNumber;
    internal void BeginRoute(string s,int p,long at){
        if(new RouteCheck(Route,ModelChoice.Empty).Alert)PreviousIssue=Route;
        if(Route.Change!=null)PreviousChange=Route.Change;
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
    internal bool PreferenceDiffers {get{return Guard.Differs(Picker);}}
    internal RouteCheck MainRoute {get{
        return Current==null?null:new RouteCheck(Current.Route,Before);
    }}
    internal bool Alert {get{return (Current!=null&&MainRoute.Alert)||Agents.Any(x=>x.Check.Alert&&(x.Current||x.Running));}}
    internal bool FingerprintChanged {get{return (Current!=null&&Current.Route.Change!=null)||
        Agents.Any(x=>x.Check.Turn.Change!=null&&(x.Current||x.Running));}}
    // Choose a single notice for a burst of records. Stronger evidence can
    // supersede a previous reminder, including one for the same agent.
    internal RouteCheck PrimaryIssue(out AgentRoute agent){
        agent=null;
        var best=MainRoute;
        if(best!=null&&!best.HasDifference)best=null;
        foreach(var row in Agents){
            var check=row.Check;
            if(!(row.Current||row.Running)||!check.HasDifference)continue;
            if(best==null||check.Priority>best.Priority||
                (check.Priority==best.Priority&&check.NoticeTime(row.At)>best.NoticeTime(agent==null?Current.At:agent.At))){
                best=check;agent=row;
            }
        }
        return best;
    }
    internal void CollectAgents(Log root,IEnumerable<Log> records,long now){
        // A thread can have both a live and an archived copy. Select the
        // freshest in one pass without sorting a group per child.
        var children=new Dictionary<string,Log>();
        foreach(var item in records){
            if(!item.Child||item.Account!=root.Account||item.Id=="")continue;
            Log existing;
            if(!children.TryGetValue(item.Id,out existing)||item.At>existing.At)children[item.Id]=item;
        }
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
                long at=Math.Max(Math.Max(child==null?0:child.At,turn.RedirectAt),link==null?0:Math.Max(link.Start,link.Finished));
                string end=pending?"":child.EndState;
                if(end==""&&link!=null&&(!reused||child.Started<=link.Finished))end=link.End;
                bool fresh=at>0&&now-at<900000;
                bool running=end==""&&fresh&&!pending&&child.Running;
                var row=new AgentRoute{Id=id,Path=path,Depth=node.Item2+1,Current=current,Running=running,Resumed=reused,At=at,
                    Dispatch=expected,Check=new RouteCheck(turn,expected),FilePath=pending?null:child.FilePath,
                    State=end!=""?end:running?"运行中":fresh&&pending?"已派发":"状态未明"};
                Agents.Add(row);
                if(child!=null)queue.Enqueue(Tuple.Create(child,row.Depth,current));
            }
        }
        Agents=Agents.OrderByDescending(x=>x.Check.Alert&&(x.Current||x.Running))
            .ThenByDescending(x=>x.Check.Turn.Change!=null&&(x.Current||x.Running)).ThenByDescending(x=>x.Running)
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
        // A resolved effort without a known selector cannot identify a mode.
        if(choice.Mode==RunMode.Unknown)choice=new ModelChoice(choice.Model,"");
        if(choice.Model=="")File.Delete(path);
        else{
            Directory.CreateDirectory(Path.GetDirectoryName(path));
            File.WriteAllLines(path,new[]{choice.Model,choice.Selection,now.ToString()});
        }
        Choice=new ModelChoice(choice.Model,choice.Selection);Since=choice.Model==""?0:now;
    }
}
}
