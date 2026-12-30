using System;
using System.Linq;
using System.IO;

namespace Pulse {
internal static class RoutingChecks {
    const string A="gpt-6.3-astra",B="gpt-6.2-sol";
    static void Test(bool ok,string label){Checks.Check(ok,"routing "+label);}
    static string Line(string kind,string body){
        return "{\"timestamp\":\"2026-12-21T01:00:00.000Z\",\"type\":\""+kind+"\",\"payload\":{"+body+"}}\n";
    }
    static string Event(string type,string data){
        return Line("event_msg","\"type\":\""+type+"\","+data);
    }
    static string Usage(string model,string id,string thread="one",string turn="t",string fingerprint=null){
        string field=fingerprint==null?"":",\"system_fingerprint\":\""+fingerprint+"\"";
        return Line("token_usage_record","\"thread_id\":\""+thread+"\",\"turn_id\":\""+turn+"\",\"response_id\":\""+id+"\",\"model\":\""+model+"\""+field+",\"usage\":{\"output_tokens\":12}");
    }
    static void Turns(){
        var l=new Log{Id="one"};
        string set=Event("thread_settings_applied","\"thread_id\":\"one\",\"thread_settings\":{\"model\":\""+A+"\",\"reasoning_effort\":\"max\"}");
        string start=Event("task_started","\"turn_id\":\"t\"");
        string ctx=Line("turn_context","\"turn_id\":\"t\",\"model\":\""+A+"\",\"effort\":\"max\"");
        Func<RouteCheck> check=()=>new RouteCheck(l.Route,ModelChoice.Empty);
        l.Line(set);l.Line(start);l.Line(ctx);
        Test(!check().Alert&&!check().Verified&&l.Route.Applied.Model==A,"pending settings before start");
        l.Line(Usage(A,"r"));var copy=l.Snapshot();l.Line(Usage(B,"r"));
        l.Line(Usage(B,"q","other"));l.Line(Usage(B,"r2","one","old"));
        l.Line(ctx.Replace("\"t\"","\"old\"").Replace(A,B));
        l.Line(Event("turn_aborted","\"turn_id\":\"old\""));
        Test(l.Running&&check().Verified&&l.Model==A&&l.Route.Responses==1,"foreign, late and duplicate records");
        l.Line(Usage(B,"new"));l.Line(Usage(A,"restored"));
        Test(check().Alert&&check().ModelDifference.Model==B&&l.Route.Reply.Model==A&&copy.Route.Responses==1,"A to B to A / independent snapshot");
        l.Line(start.Replace("\"t\"","\"t2\""));
        Test(!check().Alert&&!check().Verified&&l.Route.Responses==0&&l.PreviousIssue.OtherReply.Model==B,"new turn and previous mismatch");
        l.Line(ctx.Replace("\"t\"","\"t2\"").Replace(A,B));l.Line(set);
        Test(check().Alert&&check().Target.Model==A&&check().ModelDifference.Model==B,"applied differs from context");
        l.Line(start);l.Line(ctx);
        l.Line(Line("response_item","\"type\":\"configuration_update\",\"reasoning\":{\"effort\":\"high\"}"));
        Test(check().Alert&&check().EffortDifference.Known,"configuration changed");
        l.Line(start);l.Line(ctx);l.Line(Usage("","missing"));
        Test(!check().Verified&&!check().Alert,"unreported model");
        l.Line(Event("model_reroute","\"turn_id\":\"t\",\"from_model\":\""+A+"\",\"to_model\":\""+B+"\""));
        Test(check().Alert&&l.Route.Redirected&&l.Route.To.Model==B,"reroute event");
        l.Line(Event("turn_aborted","\"turn_id\":\"t\""));
        Test(!l.Running&&l.EndState=="已中断","aborted");
        Console.WriteLine("PASS | model / effort disagreements, redirects, duplicate, late and incomplete evidence, round reset");
    }
    internal static View FingerprintExample(){
        var log=new Log{Id="one"};
        var max=new ModelChoice(A,"max");
        log.Line(Event("task_started","\"turn_id\":\"t\""));
        log.Line(Line("turn_context","\"turn_id\":\"t\",\"model\":\""+A+"\",\"effort\":\"max\""));
        log.Line(Usage(A,"first",fingerprint:"fp_demo_A"));
        log.Line(Usage(A,"second",fingerprint:"fp_demo_B").Replace("01:00:00","01:00:01"));
        return new View{Current=log,Before=max,Picker=max};
    }
    static void Fingerprints(){
        string start=Event("task_started","\"turn_id\":\"t\"");
        var log=new Log{Id="one"};
        log.Line(Usage(A,"before",fingerprint:"fp_outside"));
        Test(log.Route.Fingerprint=="","stamp before a known turn");
        log.Line(start);
        log.Line(Line("turn_context","\"turn_id\":\"t\",\"model\":\""+A+"\",\"system_fingerprint\":\"fp_config\""));
        log.Line(Line("response_item","\"type\":\"message\",\"role\":\"assistant\",\"content\":[{\"text\":\"{\\\"system_fingerprint\\\":\\\"fp_text\\\"}\"}]"));
        Test(log.Route.Fingerprint==""&&log.Route.Change==null,"configuration and conversation text cannot supply stamps");
        foreach(var record in new[]{
            Usage(A,"missing"),Usage(A,"empty",fingerprint:""),Usage(A,"invalid",fingerprint:"fp bad"),
            Usage(A,"long",fingerprint:new string('x',97)),Usage(A,"null",fingerprint:"fp").Replace("\"fp\"","null"),
            Usage(A,"nested").Replace("\"output_tokens\"","\"system_fingerprint\":\"fp_nested\",\"output_tokens\""),
            Usage("","unlabelled",fingerprint:"fp_unknown"),Usage(A,"",fingerprint:"fp_no_id"),
            Usage(A,"no_thread",fingerprint:"fp_no_thread").Replace("\"thread_id\":\"one\",",""),
            Usage(A,"no_turn",fingerprint:"fp_no_turn").Replace("\"turn_id\":\"t\",","")}){
            log.Line(record);
            Test(log.Route.Fingerprint==""&&!log.Route.Compared&&log.Route.Change==null,"ignore malformed or unattributed stamps");
        }
        log.Line(start);
        log.Line(Usage(A,"a",fingerprint:"fp_A"));
        Test(log.Route.Fingerprint=="fp_A"&&!log.Route.Compared&&log.Route.Change==null,"first attributed stamp is a baseline");
        log.Line(Usage(A,"a",fingerprint:"fp_B"));
        log.Line(Usage(A,"other","two","t","fp_B"));
        log.Line(Usage(A,"late","one","old","fp_B"));
        log.Line(Usage(A,"same",fingerprint:"fp_A"));
        Test(log.Route.Compared&&log.Route.Change==null&&log.Route.Responses==2,"duplicate, foreign, late and identical stamps");
        var stable=log.Snapshot();
        log.Line(Usage(A,"b",fingerprint:"fp_B").Replace("01:00:00","01:00:02"));
        var switched=log.Snapshot();
        log.Line(Usage(A,"back",fingerprint:"fp_A").Replace("01:00:00","01:00:03"));
        var change=log.Route.Change;
        Test(change!=null&&change.Model==A&&change.From=="fp_A"&&change.To=="fp_B"&&change.At==log.Route.Started+2000&&
            log.Route.Fingerprint=="fp_A"&&stable.Route.Change==null&&switched.Route.Fingerprint=="fp_B","A to B to A preserves first transition and snapshots");
        log.Line(Usage(A,"unavailable"));
        Test(log.Route.Fingerprint==""&&!log.Route.Compared&&log.Route.Change==change,"missing latest stamp does not erase a change");
        log.Line(Event("task_started","\"turn_id\":\"next\""));
        Test(log.PreviousChange==change&&log.PreviousIssue==null&&log.Route.Change==null,"fingerprint history separate from model issues");
        log.Line(Usage(A,"next","one","next","fp_C"));
        Test(log.Route.Compared&&log.Route.Change!=null&&log.Route.Change.From=="fp_A"&&log.Route.Change.To=="fp_C","same thread and model across turns");
        log.Line(Event("task_started","\"turn_id\":\"different\""));
        log.Line(Usage(B,"new","one","different","fp_D"));
        Test(!log.Route.Compared&&log.Route.Change==null&&log.Route.Fingerprint=="fp_D","new model starts its own baseline");
        log.Line(Usage(A,"unbound","one","different","fp_bad").Replace("\"thread_id\":\"one\",",""));
        log.Line(Usage(B,"reset","one","different","fp_E"));
        Test(log.Route.Change!=null&&log.Route.Change.From=="fp_D","unattributed response cannot discard a baseline");

        var root=new Log{Id="one"};root.Line(start);root.Line(Usage(A,"first",fingerprint:"fp_root"));
        var old=new Log{Id="old",Child=true,ParentId=root.Id};
        old.Line(Event("task_started","\"turn_id\":\"c\",\"root_turn_id\":\"previous\""));
        old.Line(Usage(A,"first","old","c","fp_old"));old.Line(Usage(A,"second","old","c","fp_other"));
        old.Line(Event("task_complete","\"turn_id\":\"c\""));
        var worker=new Log{Id="worker",Child=true,ParentId=root.Id};
        worker.Line(Event("task_started","\"turn_id\":\"c\",\"root_turn_id\":\"t\""));
        worker.Line(Usage(A,"first","worker","c","fp_X"));
        var v=new View{Current=root};
        v.CollectAgents(root,new[]{old,worker},root.At);
        AgentRoute agent;
        Test(v.Agents.Single(x=>x.Id=="old").Check.Turn.Change!=null&&!v.FingerprintChanged&&!v.Alert&&
            v.PrimaryIssue(out agent)==null,"historical child evidence stays local");
        worker.Line(Usage(A,"second","worker","c","fp_Y"));
        var active=new View{Current=root};
        active.CollectAgents(root,new[]{old,worker},root.At);
        var issue=active.PrimaryIssue(out agent);
        Test(active.FingerprintChanged&&!active.Alert&&agent!=null&&agent.Id=="worker"&&!agent.Pending&&issue!=null&&issue.Turn.Change.From=="fp_X"&&
            !v.FingerprintChanged&&root.Route.Change==null,"active child isolated from siblings, parent and previous snapshot");

        var main=FingerprintExample();
        var first=main.PrimaryIssue(out agent);
        Test(main.FingerprintChanged&&!main.Alert&&agent==null&&first!=null&&first.HasDifference&&first.Verified&&first.Status=="指纹变化"&&
            first.NoticeTime(0)==main.Current.Route.Started+1000,"stamp warning with matching reported model");
        worker.Line(Usage(B,"different","worker","c","fp_Z"));
        main.CollectAgents(main.Current,new[]{worker},main.Current.At);
        var red=main.PrimaryIssue(out agent);
        Test(main.Alert&&agent!=null&&agent.Id=="worker"&&red.ModelDifference.Model==B&&red.Priority>first.Priority,
            "child model discrepancy overrides newer fingerprint warning");
        long previous=main.Current.At;
        main.Current.Line(Event("model_reroute","\"turn_id\":\"t\",\"thread_id\":\"one\",\"from_model\":\""+A+"\",\"to_model\":\""+B+"\"")
            .Replace("01:00:00","01:03:00"));
        var redirect=main.PrimaryIssue(out agent);
        Test(agent==null&&redirect!=null&&redirect.Turn.Redirected&&redirect.Priority>red.Priority&&redirect.NoticeTime(previous)==main.Current.Route.Started+180000,
            "explicit reroute wins using its own timestamp even after idle activity");
        Console.WriteLine("PASS | fingerprint source, attribution, snapshots, turn and agent isolation, warning priority and reroute time");
    }
    static void Persistent(){
        var local=new ModelChoice(A,"persistent");
        var picker=ModelChoice.ParsePicker("GPT-6.3 Astra · Persistent");
        var root=new Log{Id="parent"};
        root.Line(Event("task_started","\"turn_id\":\"one\""));
        root.Line(Line("turn_context","\"turn_id\":\"one\",\"model\":\""+A+"\",\"effort\":\"persistent\""));
        root.Line(Event("thread_settings_applied","\"thread_id\":\"parent\",\"thread_settings\":{\"model\":\""+A+"\",\"reasoning_effort\":\"persistent\"}"));
        root.Line(Line("response_item","\"type\":\"configuration_update\",\"reasoning\":{\"effort\":\"disabled\"}"));
        root.Line(Usage(A,"main","parent","one"));
        root.Line(Event("item_completed","\"thread_id\":\"parent\",\"turn_id\":\"one\",\"item\":{\"type\":\"SubAgentActivity\",\"kind\":\"started\",\"model\":\""+A+"\",\"reasoning_effort\":\"disabled\",\"agent_thread_id\":\"worker\"}"));
        var dispatch=root.Dispatches["worker"].Expected;
        Test(dispatch.PersistentAlias&&dispatch.Same(local)&&root.Route.Update.PersistentAlias&&picker.Same(local),"API alias sources");
        Test(dispatch.Mode==RunMode.Persistent&&dispatch.Effort==""&&root.Route.Config.Effort=="","Persistent never occupies fixed effort");
        var v=new View{Current=root,Picker=picker,Before=picker,Guard=local};
        Test(v.MainRoute.Verified&&!v.Alert,"Persistent picker, pinned value and update agree");
        var child=new TurnRoute{Context=local,Applied=local};
        child.Response(A,2);
        Test(new RouteCheck(child,dispatch).Verified,"Persistent from parent even without update");
        child.Update=ModelChoice.FromRequest("","disabled");
        Test(new RouteCheck(child,dispatch).Verified,"Persistent child with update");
        child.Response(B,3);
        var changed=new RouteCheck(child,dispatch);
        Test(changed.Alert&&changed.ModelDifference.Model==B&&!changed.EffortDifference.Known,"model change still reported");
        foreach(var effort in new[]{"max","high","none","low","ultra"}){
            var other=new ModelChoice(A,effort);
            var diff=new RouteCheck(new TurnRoute{Context=other},dispatch);
            Test(diff.ModeDifference.Known&&!diff.EffortDifference.Known&&diff.Status=="模式不符","real child mode change "+effort);
            Test(new RouteCheck(root.Route,other).ModeDifference.Known,"pre-send mode change "+effort);
        }
        Test(!new ModelChoice(A,"disabled").Same(local)&&!new ModelChoice(A,"").Same(local),"no blanket normalization of local or missing values");
        root.Line(Event("task_started","\"turn_id\":\"two\""));
        Test(root.PreviousIssue==null,"no false historical difference");
        Console.WriteLine("PASS | Persistent request alias, picker, guard, parent, child, missing update and real mismatches");
    }
    static void Modes(string home){
        var ultra=ModelChoice.ParsePicker("GPT-6.3 Astra Ultra");
        var wire=ModelChoice.FromRequest("","xhigh");
        var max=new ModelChoice(A,"max");
        Test(ultra.Mode==RunMode.Ultra&&ultra.Effort==""&&wire.Mode==RunMode.Unknown,"Ultra is independent from request strength");
        Test(max.Mode==RunMode.Standard&&!ultra.EffortDiffers(max)&&ultra.ModeDiffers(max),"cross-mode classification");
        foreach(var effort in new[]{"low","medium","high","xhigh","max"}){
            var choice=new ModelChoice(A,effort);
            Test(choice.Mode==RunMode.Standard&&choice.Effort==effort,"standard "+effort);
        }
        var turn=new TurnRoute{Context=ultra,Applied=ultra};
        turn.Response(A,1);
        Test(turn.Config.Mode==RunMode.Ultra&&turn.Config.Effort=="","Ultra without request strength");
        turn.Update=wire;
        Test(turn.Config.Mode==RunMode.Ultra&&turn.Config.Effort=="xhigh"&&new RouteCheck(turn,ultra).Verified,"independent Ultra effort");
        Test(new RouteCheck(turn,ModelChoice.FromRequest(A,"xhigh")).Verified,"resolved Ultra dispatch");
        Test(new RouteCheck(turn,ModelChoice.FromRequest(A,"max")).EffortDifference.Known,"different request strengths");
        Test(new RouteCheck(turn,new ModelChoice(A,"xhigh")).Status=="模式不符","selected XHigh is not Ultra");
        var fixedDiff=new RouteCheck(new TurnRoute{Context=new ModelChoice(A,"high")},max);
        Test(fixedDiff.Status=="强度不符"&&!fixedDiff.ModeDifference.Known,"standard effort changed");
        Test(!new RouteCheck(new TurnRoute{Context=ModelChoice.Empty},ultra).Alert,"absent mode is unknown");
        Test(new TurnRoute{Context=ultra,Applied=max}.Config.Effort=="","never borrow effort from another mode");
        Test(new TurnRoute{Context=ultra,Applied=new ModelChoice(B,"low")}.Config.Effort=="","never borrow effort from another model");
        string path=Path.Combine(home,"test-guard.txt");
        var partialGuard=new RouteGuard();
        partialGuard.Save(path,ModelChoice.FromRequest(A,"xhigh"),123);
        Test(partialGuard.Choice.Model==A&&partialGuard.Choice.Mode==RunMode.Unknown&&partialGuard.Choice.Effort=="","guard cannot infer selection from a request");
        foreach(var selection in new[]{"persistent","ultra","max"}){
            File.WriteAllLines(path,new[]{A,selection,"123"});
            var guard=new RouteGuard();guard.Load(path);
            Test(guard.Choice.Selection==selection&&guard.Since==123,"old preference "+selection);
            guard.Save(path,selection=="ultra"?turn.Config:guard.Choice,456);
            Test(File.ReadAllLines(path)[1]==selection&&guard.Choice.Selection==selection,"round trip "+selection);
        }
        Console.WriteLine("PASS | separate mode/effort, Ultra request strength, unknown evidence and 2.9.1 preferences");
    }
    static void Picker(string home){
        var a=ModelChoice.ParsePicker("GPT-6.3 Astra \u00a0 Max");
        var b=ModelChoice.ParsePicker("GPT-6.2 Sol · Extra high");
        Test(a.Model==A&&a.Effort=="max"&&b.Model==B&&b.Effort=="xhigh","selector normalization");
        Test(!ModelChoice.ParsePicker("Choose model").Known&&!ModelChoice.ParsePicker("GPT-6.2 Sol · unknown").Known,"unknown labels");
        var history=new PickerHistory();
        history.Add(new PickerHistory.Reading{At=1000,Choice=a});history.Add(new PickerHistory.Reading{At=1400,Choice=b});
        Test(history.Before("a",1320)==a&&history.Before("a",1320)==a&&!history.Before("b",1000).Known,"picker frozen before start");
        Test(!history.Before("b",4410).Known,"expired picker");
        history.Reset();Test(!history.Before("b",1500).Known&&history.Before("a",1320)==a,"navigation");
        history.Add(new PickerHistory.Reading{At=2800,Choice=b});history.Navigate(true);
        Test(history.Before("new",2900,true)==b&&!history.Before("old",2900,false).Known,"new chat only");
        history.Navigate(false);Test(!history.Before("another",3000,true).Known,"no draft leakage");
        var guard=new RouteGuard();string path=Path.Combine(home,"route-guard.txt");
        guard.Save(path,b,1350);guard=new RouteGuard();guard.Load(path);
        var v=new View{Current=new Log{Route=new TurnRoute{Started=1300,Context=a,Reply=a}},Guard=guard.Choice,Picker=a};
        Test(v.PreferenceDiffers&&!v.Alert&&v.MainRoute.Verified,"preflight vs previous round");
        v.Current.Route.Started=1400;v.Picker=b;
        Test(!v.PreferenceDiffers&&!v.Alert&&v.MainRoute.Verified,"no snapshot after restart, live picker is for the next turn");
        v.Guard=a;v.Before=b;
        Test(v.Alert&&v.MainRoute.ModelDifference.Same(a)&&v.MainRoute.Target.Same(b),"actual mismatch even if guard matches execution");
        v.Guard=ModelChoice.Empty;
        Test(v.MainRoute.Alert,"pre-send sample mismatch without a preference");
        guard.Save(path,ModelChoice.Empty,1500);Test(!File.Exists(path)&&!guard.Choice.Known,"disable guard");
        Console.WriteLine("PASS | picker, pre-send snapshots, persistent guard and scope");
    }
    internal static View PreferenceExample(){
        var max=new ModelChoice(A,"max");
        var turn=new TurnRoute{Started=100,Context=max,Applied=max};
        for(int i=0;i<5;i++)turn.Response(A,101+i);
        var v=new View{Current=new Log{Model=A,Route=turn,Running=true},Before=max,Picker=max,Guard=new ModelChoice(A,"persistent")};
        foreach(string name in new[]{"build","review","test"}){
            var expected=ModelChoice.FromRequest(A,"max");
            var child=new TurnRoute{Context=max,Applied=max};
            if(name!="test")child.Response(A,102);
            v.Agents.Add(new AgentRoute{Id=name,Path="/root/"+name,Current=true,Running=true,State="运行中",
                Dispatch=expected,Check=new RouteCheck(child,expected)});
        }
        return v;
    }
    static void PreferenceScope(){
        var v=PreferenceExample();
        var max=v.Before;
        Test(v.PreferenceDiffers&&!v.Alert&&v.MainRoute.Verified&&v.MainRoute.Turn.Responses==5&&
            v.Agents.Count==3&&v.Agents.Count(x=>x.Check.Verified)==2&&v.Agents.Last().Check.Status=="待核对响应",
            "persistent preference is advisory during a consistent Max turn with a pending child");
        v.Picker=v.Guard;
        Test(!v.PreferenceDiffers&&v.MainRoute.Target.Same(max)&&!v.Alert,"next selection never rewrites existing evidence");
        v.Picker=v.Before=ModelChoice.Empty;
        Test(!v.PreferenceDiffers&&!v.Alert&&v.MainRoute.Verified,"no stale preference after restart");
        v.Current.Route.Applied=v.Guard;
        Test(v.Alert&&v.MainRoute.ModeDifference.Same(max),"without a snapshot, compare the turn's own settings");
        v.Current.Route.Applied=max;
        v.Before=v.Guard;
        Test(v.Alert&&v.MainRoute.Status=="模式不符","observed Persistent to standard remains visible");
        v.Before=v.Picker=max;
        v.Current.Route.Response(B,110);v.Current.Route.Response(A,111);
        Test(v.PreferenceDiffers&&v.Alert&&v.MainRoute.ModelDifference.Model==B&&!v.MainRoute.ModeDifference.Known,"temporary model change with unrelated preference");
        v.Current=new Log{Route=new TurnRoute()};
        v.Before=ModelChoice.Empty;
        v.Current.Route.Response(A,123);
        Test(!v.Alert&&!v.MainRoute.Verified&&v.MainRoute.Status=="缺少预期型号","guard alone cannot certify a response");
        Console.WriteLine("PASS | global preference isolated from snapshots, missing evidence, model changes and child checks");
    }
    internal static View Fixture(string home,int count){
        string id=RouteFixtures.Build(home,count);
        var db=new Catalog(home);db.Refresh();
        return db.Read("",DateTime.Now,id);
    }
    internal static void Run(){
        Turns();Fingerprints();Persistent();PreferenceScope();
        var dir=Directory.CreateDirectory(Path.Combine(Path.GetTempPath(),"pulse-routing-"+Guid.NewGuid().ToString("N")));
        try{
            Modes(dir.FullName);Picker(dir.FullName);
            var v=Fixture(dir.FullName,128);
            Test(v.MainRoute.Verified&&v.MainRoute.Turn.Responses==2&&v.Current.Sum.Total==240,"main isolated");
            Test(v.Agents.Count==128&&v.Agents.All(x=>x.Current)&&v.Agents.Count(x=>x.Running)==1&&v.Agents.Count(x=>x.Check.Alert)==1,"128 children");
            var good=v.Agents.Single(x=>x.Name=="review");var bad=v.Agents.First();
            Test(good.Check.Verified&&good.Check.Turn.Responses==1&&good.Check.Turn.Config.Effort=="low"&&good.State=="已完成","forked history / child model independent");
            Test(bad.Name=="build"&&bad.Check.ModelDifference.Model==B&&bad.Check.EffortDifference.Effort=="high"&&bad.Running&&v.Alert,"per-agent check");
            var waiting=v.Agents.Single(x=>x.Name=="verify");
            Test(!waiting.Running&&waiting.Pending&&waiting.State=="已派发"&&!waiting.Check.Turn.Reply.Known&&waiting.Dispatch.Effort=="medium","missing rollout");
            Test(v.Agents.Count(x=>x.Pending)==1&&!bad.Pending&&!good.Pending,"pending excludes verified and mismatched agents");
            Test(v.Choices.Count==1&&v.AccountToday.Total==240+127*120,"account totals");
            var old=new Log{Id="r",Account="a",Route=new TurnRoute{Id="z"}};
            var child=new Log{Id="c",ParentId="r",Child=true,Account="a",Running=true,At=10,Route=new TurnRoute{Root="z"}};
            var nested=new Log{Id="nested",ParentId="c",Child=true,Account="a",Route=new TurnRoute{Root="z"},EndState="已中断"};
            var foreign=new Log{Id="x",ParentId="r",Child=true,Account="b"};
            var stale=new Log{Id="c",ParentId="r",Child=true,Account="a",At=3,Archived=true,EndState="已完成"};
            var view=new View();view.CollectAgents(old,new[]{old,stale,child,nested,foreign},1000000);
            Test(view.Agents.Count==2&&view.Agents.Any(x=>x.Depth==2&&x.State=="已中断")&&view.Agents.Any(x=>x.Id=="c"&&x.State=="状态未明"),"nested / stale / account isolation");
            Console.WriteLine("PASS | 128 agents, copy boundary, fork/parent, missing file, account isolation and stale status");
        }finally{
            if(dir.Parent.FullName.TrimEnd('\\')==Path.GetFullPath(Path.GetTempPath()).TrimEnd('\\')&&dir.Name.StartsWith("pulse-routing-",StringComparison.Ordinal))dir.Delete(true);
        }
    }
    internal static void Live(Catalog data){
        string id=Environment.GetEnvironmentVariable("CODEX_THREAD_ID");
        var v=data.Read("",DateTime.Now,id);
        if(v.Current!=null){
            var t=v.Current.Route;
            Console.WriteLine("Local session | configured {0}/{1} usage {2} x{3}, issues {4}, agents {5}, current {6}",t.Config.Model,t.Config.Selection,t.Reply.Model,t.Responses,v.Alert,v.Agents.Count,v.Agents.Count(x=>x.Current));
            foreach(var a in v.Agents.Take(4))Console.WriteLine("Agent | dispatched {0}/{1}, turn {2}/{3}, reply {4}, {5}, {6}",a.Dispatch.Model,a.Dispatch.Selection,a.Check.Turn.Config.Model,a.Check.Turn.Config.Selection,a.Check.Turn.Reply.Model,a.State,a.Check.Status);
        }
        var snap=data.Read("",DateTime.Now);
        foreach(var chat in snap.Choices.Select(x=>data.Read("",DateTime.Now,x.Id)).OrderByDescending(x=>x.Agents.Count).Take(3)){
            Console.WriteLine("Local replay | agents {0}, response evidence {1}, alerts {2}, active {3}",chat.Agents.Count,chat.Agents.Count(x=>x.Check.Turn.Reply.Known),chat.Agents.Count(x=>x.Check.Alert),chat.Agents.Count(x=>x.Running));
            foreach(var g in chat.Agents.Where(x=>x.Check.Alert).GroupBy(x=>string.Join(" ",x.Dispatch.Model,x.Dispatch.Selection,"|",x.Check.Turn.Applied.Model,x.Check.Turn.Applied.Selection,"|",x.Check.Turn.Config.Model,x.Check.Turn.Config.Selection,"|",x.Check.Turn.Reply.Model,"|",x.Check.Turn.Prior.Model,x.Check.Turn.Prior.Selection,"|",x.Check.Status)).Take(5))
                Console.WriteLine("  dispatch / settings / turn / response / previous  {0} x{1}",g.Key,g.Count());
        }
    }
}
}
