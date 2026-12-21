using System;
using System.IO;
using System.Diagnostics;
using System.Linq;
using System.Text;
using System.Globalization;
namespace Pulse {
class Checks {
    public static void Check(bool ok,string what){if(!ok)throw new Exception("FAILED: "+what);}
    static string L(string k,string p,int sec) {
        return "{\"timestamp\":\"2026-12-13T12:00:"+sec.ToString("00")+".000Z\",\"type\":\""+k+"\",\"payload\":{"+p+"}}\n";
    }
    static string Msg(string t,string p,int sec){return L("event_msg","\"type\":\""+t+"\","+p,sec);}
    static string Record(string id,int sec){return L("token_usage_record","\"response_id\":\""+id+"\",\"model\":\"gpt-test\",\"usage\":{\"input_tokens\":100,\"cached_input_tokens\":80,\"output_tokens\":20,\"total_tokens\":120}",sec);}
    static string Nav(int window,string route){
        return "info [electron-message-handler] IAB_LIFECYCLE received browser sidebar owner sync conversationId=client-new-thread:placeholder ownerRoutePath="+route+" windowId="+window+"\r\n";
    }
    static void LogLocations(){
        string local=Path.Combine(Path.GetTempPath(),"pulse-roots-"+Guid.NewGuid().ToString("N"));
        string plain=Path.Combine(local,"Codex","Logs");
        string cache=Path.Combine(local,"Packages","OpenAI.Codex_2p2nqsd0c76g0","LocalCache","Local","Codex","Logs","2026","12","19");
        int pid=Process.GetCurrentProcess().Id;
        string name="codex-desktop-test-"+pid+"-t0-i1-000000-0.log";
        string a=Guid.NewGuid().ToString(),b=Guid.NewGuid().ToString();
        string file=Path.Combine(cache,name);
        Func<string> read=()=>new DesktopRoutes(null,local).Read(pid,501);
        Directory.CreateDirectory(local);
        try{
            Check(read()=="","no logs means waiting");
            Directory.CreateDirectory(cache);
            File.WriteAllText(file,Nav(1,"/local/"+a));
            var routes=new DesktopRoutes(null,local);
            Check(routes.Read(pid,501)==a,"MSIX only");
            File.AppendAllText(file,Nav(1,"/local/"+b));
            Check(routes.Read(pid,501)==b,"MSIX incremental navigation");
            Check(new DesktopRoutes(plain,local).Read(pid,501)=="","explicit root stays isolated");
            Directory.CreateDirectory(plain);
            File.WriteAllText(Path.Combine(plain,name),Nav(1,"/local/"+a));
            Check(read()==b,"no replay from secondary root");
            using(var locked=File.Open(file,FileMode.Open,FileAccess.Read,FileShare.None))
                Check(read()==a,"unreadable package log falls back");
            File.Move(file,Path.Combine(cache,"codex-desktop-test-"+(pid+1)+"-t0-i1-000000-0.log"));
            Check(read()==a,"ignore other PID in package cache");
            Directory.Move(Path.Combine(local,"Packages"),Path.Combine(local,"offline"));
            Check(read()==a,"classic directory only");
            Console.WriteLine("PASS | MSIX / classic / both / unavailable / PID / explicit override / navigation");
        }finally{
            var temp=new DirectoryInfo(local);
            if(temp.Parent.FullName.TrimEnd(Path.DirectorySeparatorChar)==Path.GetFullPath(Path.GetTempPath()).TrimEnd(Path.DirectorySeparatorChar)
                &&temp.Name.StartsWith("pulse-roots-",StringComparison.Ordinal))temp.Delete(true);
        }
    }
    public static void Navigation(){
        string dir=Path.Combine(Path.GetTempPath(),"pulse-nav-"+Guid.NewGuid().ToString("N")),d=Path.Combine(dir,"sessions");
        Directory.CreateDirectory(d);
        int pid=Process.GetCurrentProcess().Id;
        string a=Guid.NewGuid().ToString(),b=Guid.NewGuid().ToString(),af=Path.Combine(d,"rollout-a.jsonl"),bf=Path.Combine(d,"rollout-b.jsonl");
        string f=Path.Combine(dir,"codex-desktop-test-"+pid+"-t0-i1-000000-0.log");
        try{
            string meta=L("session_meta","\"creator_account_id\":\"account\",\"id\":\""+a+"\",\"thread_source\":\"user\"",0);
            string start=Msg("task_started","\"model_context_window\":258400",1);
            string model=L("turn_context","\"model\":\"gpt-6.3-astra\"",2);
            File.WriteAllText(af,meta+start+model+Record("a1",9).Replace("gpt-test","gpt-6.3-astra"));
            File.WriteAllText(bf,meta.Replace(a,b).Replace("user","agent_created_thread")+start.Replace("258400","475000")+model.Replace("6.3-astra","6.2-sol")+Record("b1",4).Replace("gpt-test","gpt-6.2-sol").Replace("100","270"));
            string na=Nav(1,"/local/"+a),nb=Nav(1,"/local/"+b);
            File.WriteAllText(f,na+nb.TrimEnd());
            var c=new Catalog(dir);c.Refresh();var routes=new DesktopRoutes(dir);
            var date=DateTimeOffset.Parse("2026-12-13T12:00:08Z").LocalDateTime;
            Func<long,View> read=h=>{var route=routes.Read(pid,h);return c.ForPanel(routes.Pool(h),date,route);};
            Check(read(501).Current.Id==a&&read(501).Choices.Count==1,"partial navigation pending");
            File.AppendAllText(f,"\r\n");
            var v=read(501);Check(v.Desktop&&!v.Manual&&v.Current.Id==b&&v.Current.Model=="gpt-6.2-sol"&&v.Current.Window==475000&&v.Current.Context==290,"older visible session");
            File.AppendAllText(af,Record("a2",12).Replace("gpt-test","gpt-6.3-astra"));c.Refresh();
            Check(c.Read("",DateTime.Now).Current.Id==a&&read(501).Current.Id==b,"background writes cannot steal focus");
            var front=read(501);
            Check(front.Choices.Count==2&&front.Choices[0].Id==b&&front.Today.Total==290&&front.Month.Total==290&&front.Days.Single().Value.Total==290&&front.AccountToday.Total==530,"daily and monthly counts are per chat");
            Check(front.Current.Samples.Count==1&&front.Current.Sum.Cached==80&&front.Current.Context==290,"no cross-thread samples");
            Check(c.Read(a,DateTime.Now,b).Manual&&c.Read(a,DateTime.Now,b).Current.Id==a,"manual override");
            for(int i=0;i<40;i++){
                File.AppendAllText(f,i%2==0?na:nb);var l=read(501).Current;
                Check(i%2==0?l.Id==a&&l.Model=="gpt-6.3-astra"&&l.Window==258400&&l.Context==120:l.Id==b&&l.Model=="gpt-6.2-sol"&&l.Window==475000&&l.Context==290,"navigation replay");
            }
            File.AppendAllText(f,Nav(1,"/local/client-new-thread:pending"));Check(read(501).Current==null&&routes.InDraft(501),"new conversation");
            File.AppendAllText(f,Nav(1,"/local/"+Guid.NewGuid().ToString()));Check(read(501).Current==null&&!routes.InDraft(501),"unmatched id");
            File.AppendAllText(f,nb);Check(read(501).Current.Id==b,"recovery");
            Check(read(909).Current==null&&read(909).Current==null,"second HWND awaiting its own route");
            File.AppendAllText(f,Nav(2,"/local/"+a)+"info rendererWindowFocused=true rendererWindowId=2\n");
            Check(read(909).Current.Id==a&&read(501).Current.Id==b&&read(909).Current.Id==a,"two top-level windows");
            var first=routes.Pool(501);var second=routes.Pool(909);
            Check(first!=second&&read(909).Choices.Single().Id==a&&read(501).Choices.Count==2,"per-window visit list");
            second.Pin(a,b);Check(!read(909).Manual&&read(909).Current.Id==a,"reject an unvisited chat");
            first.Pin(b,a);Check(read(501).Manual&&read(501).Current.Id==a&&!read(909).Manual,"manual selection only affects origin");
            File.AppendAllText(f,na);Check(!read(501).Manual&&read(501).Today.Total==240,"same HWND new chat ignores old pin");
            File.AppendAllText(f,nb);Check(read(501).Manual&&read(501).Current.Id==a,"same chat restores pin");
            first.Pin(b,"");Check(!read(501).Manual&&read(501).Current.Id==b,"unpin");
            File.AppendAllText(f,nb+"info rendererWindowFocused=false rendererWindowId=1\n");
            Check(read(909).Current.Id==a,"background navigation");
            File.AppendAllText(f,"info rendererWindowFocused=true rendererWindowId=1\n");
            Check(read(909).Current.Id==a&&read(501).Current.Id==b,"delayed focus record cannot overwrite a binding");
            File.AppendAllText(af,start.Replace("258400","475000")+Msg("thread_settings_applied","\"thread_id\":\""+a+"\",\"thread_settings\":{\"model\":\"gpt-6.2-sol\"}",15));c.Refresh();
            var switched=read(909).Current;
            Check(switched.Model=="gpt-6.2-sol"&&switched.Window==475000&&switched.Context==0,"new turn does not mix previous usage");
            File.AppendAllText(af,Record("a3",17).Replace("gpt-test","gpt-6.2-sol"));c.Refresh();
            Check(read(909).Current.Context==120&&read(909).Current.Sum.Total==360,"same thread new request");
            var stable=read(501);
            Check(stable.Current.Context==290&&stable.Month.Total==290&&stable.Today.Total==290&&stable.AccountToday.Total==650&&stable.Current.Sum.Cached==80,"same model different thread counters");
            File.AppendAllText(f,Nav(2,"/local/"+b));Check(read(909).Current.Id==b&&!read(909).Manual,"same route in two windows");
            second.Pin(b,a);Check(read(909).Manual&&read(909).Today.Total==360&&read(501).Today.Total==290&&!read(501).Manual,"independent pin on same route");
            foreach(string path in new[]{"/settings/account","/settings/usage?tab=overview","/settings","/settings#usage"}){
                File.AppendAllText(f,Nav(2,path)+"info rendererWindowFocused=true rendererWindowId=2\n");
                Check(routes.Read(pid,909)==""&&routes.InSettings(909)&&!routes.InSettings(501),"settings gate "+path);
                var reboot=new DesktopRoutes(dir);
                reboot.Read(pid,700);
                Check(reboot.InSettings(700),"startup in settings");
            }
            foreach(string path in new[]{"/","/local/client-new-thread:pending","/settings-test","/local/"+b+"?ref=/settings/usage"}){
                File.AppendAllText(f,Nav(2,path));
                routes.Read(pid,909);
                Check(!routes.InSettings(909),"leaving settings "+path);
            }
            File.AppendAllText(f,Nav(2,"/settings/usage"));routes.Read(pid,909);
            routes.ForgetClosed(h=>h==501);Check(routes.Pool(909)==null&&read(501).Today.Total==290,"discard closed pool only");
            Check(!routes.InSettings(909)&&!routes.InSettings(501),"forget settings with closed window");
            Console.WriteLine("PASS | settings, account, usage, startup, navigation back, new chat, window isolation");
            Console.WriteLine("PASS | window-local conversation lists / isolated pins / per-thread day, month, context and cache / same model / window close");
            Console.WriteLine("PASS | 40 route switches / background writes / partial event / manual pin / unknown route / two windows / same-thread model change");
        }finally{
            File.Delete(af);File.Delete(bf);File.Delete(f);Directory.Delete(d);Directory.Delete(dir);
        }
    }
    static void Live(Catalog c){
        foreach(var p in Process.GetProcessesByName("ChatGPT")){
            using(p){
                if(p.MainWindowHandle==IntPtr.Zero)continue;
                var routes=new DesktopRoutes();var sw=Stopwatch.StartNew();
                var id=routes.Read(p.Id,p.MainWindowHandle.ToInt64());var pool=routes.Pool(p.MainWindowHandle.ToInt64());var v=c.ForPanel(pool,DateTime.Now,id);
                Console.WriteLine("desktop navigation + snapshot ms "+sw.ElapsedMilliseconds);
                if(v.Current==null){Console.WriteLine("No current local conversation");continue;}
                Console.WriteLine("visible {0} {1}/{2}, errors {3}, in window {4}",v.Current.Model,v.Current.Context,v.Current.Window,v.Errors,v.Choices.Count);
                foreach(var x in v.Choices.Take(3)){
                    var current=c.ForPanel(pool,DateTime.Now,x.Id);var l=current.Current;
                    Console.WriteLine("  {0} {1} {2}/{3} day {4} month {5} all {6} cached {7}",l.Id==id?"visible":"other",l.Model,l.Context,l.Window,current.Today.Total,current.Month.Total,l.Sum.Total,l.Sum.Cached);
                }
            }
        }
    }
    static void ForecastTests(){
        long day=86400,now=new DateTimeOffset(new DateTime(2026,12,14,15,0,0,DateTimeKind.Local)).ToUnixTimeSeconds();
        var q=new WindowLimit{Minutes=10080,Reset=now+5*day,Remaining=70};
        Func<long,double,Reading> point=(ago,used)=>new Reading{At=now-ago,Reset=q.Reset,Used=used};
        var first=point(day,10);var mid=point(16*3600,20);var last=point(0,30);
        mid.Reset+=2;
        var old=point(1200,98);old.Reset-=day*7;
        var history=new[]{old,last,first,mid,mid,last};
        var w=Week.Build(history,q,now);
        Check(w.Today==10&&w.Rate==20&&w.Marker==71&&w.Exhaust==now+302400,"weekly rate / ETA / duplicates / jitter / rollover");
        for(int i=0;i<100;i++){
            var t=q.Reset-7*day+i*6048;
            Check(Week.Build(new[]{point(now-t,30)},q,t).Marker==100-i,"step "+i);
            Check(Week.RemainingPercent(i*6048+3023)==i&&Week.RemainingPercent(i*6048+3024)==i+1,"rounding "+i);
        }
        Check(Week.RemainingPercent(1)==0&&Week.RemainingPercent(604805)==100,"week edges");
        Check(Week.Build(history,q,q.Reset)==null,"expired cycle");
        Check(Week.Build(new[]{last},q,now).Rate<0,"insufficient data");
        Check(Week.Build(history,q,now+14400).Stale,"paused stale estimate");
        var slow=Week.Build(new[]{point(day,28),last},q,now);
        Check(slow.Rate==2&&slow.Exhaust==0,"survives reset");
        var flat=Week.Build(new[]{point(day,30),last},q,now);
        Check(flat.Rate==0&&flat.Exhaust==0,"no usage");
        q.Remaining=0;Check(Week.Build(new[]{point(0,100)},q,now).Exhaust==now,"exhausted");
        var a=new Log();var b=new Log();
        a.Line(L("compacted","\"message\":\"\"",1));
        var snapshot=a.Snapshot();
        a.Line(L("response_item","\"type\":\"compaction\"",2));
        a.Line(Msg("item_completed","\"item\":{\"type\":\"ContextCompaction\"}",3));
        a.Line(L("compacted","\"message\":\"\"",4));
        Check(snapshot.Compressions==1&&a.Compressions==2&&b.Compressions==0,"isolated completed compactions");
        Console.WriteLine("PASS | weekly pace / all 100 steps / reset / ETA / duplicate snapshots / compaction scope");
    }
    public static void TrendTests(){
        var date=new DateTime(2026,1,1,0,0,0,DateTimeKind.Local);
        Check(Week.FirstDay(date,false)==date.AddDays(-6),"rolling seven dates");
        Check(Week.FirstDay(date,true)==new DateTime(2025,12,22),"previous calendar week at year boundary");
        for(int i=0;i<7;i++){
            var monday=new DateTime(2026,1,5);
            Check(Week.FirstDay(monday.AddDays(i),true)==monday.AddDays(-7),"Monday through Sunday");
        }
        const long day=86400;
        long t=new DateTimeOffset(date).ToUnixTimeSeconds(),reset=t+6*3600,next=reset+7*day;
        Func<long,long,double,Reading> p=(at,r,u)=>new Reading{At=at,Reset=r,Used=u};
        var points=new[]{
            p(t-2*day,reset,23),p(t-3600,reset,29),p(t+3600,reset,30),p(t+3602,reset+3,30),
            p(t+7200,reset,28),p(reset+2,next,0),p(reset+120,next,7),p(reset+120,next,7),
            p(t+day+5400,next,7),p(t+3*day+3600,next,11),p(t+4*day,next,80),p(reset+10,reset,92)};
        var days=Week.Trend(points.Reverse(),t+3*day+7200);
        Check(days.Count==4&&!days.ContainsKey(date.AddDays(-2)),"unknown baseline, future and expired readings");
        Check(days[date.AddDays(-1)].Single()==6&&days[date].SequenceEqual(new double[]{1,7}),"reset-day portions, duplicates, jitter and stale counters");
        Check(days[date.AddDays(1)].Single()==0&&!days.ContainsKey(date.AddDays(2))&&days[date.AddDays(3)].Single()==4,"zero, missing day and resumed usage");
        Check(Week.Trend(new Reading[0],t).Count==0,"empty quota history");
        Console.WriteLine("PASS | seven-day trend / previous calendar week / split reset day / gaps and measured zero");
    }
    static void FastRouteChecks(string home,string main,string child){
        var day=DateTimeOffset.Parse("2026-12-13T12:00:08Z").LocalDateTime;
        Func<string,string,string> usage=(id,fp)=>Record(id+fp,4).Replace("\"usage\":",
            "\"thread_id\":\""+id+"\",\"turn_id\":\"t\",\"system_fingerprint\":\""+fp+"\",\"usage\":");
        var started=Msg("task_started","\"turn_id\":\"t\",\"root_turn_id\":\"t\"",1);
        File.WriteAllText(main,L("session_meta","\"id\":\"main\",\"thread_source\":\"user\"",0)+started+usage("main","fp_A"));
        File.WriteAllText(child,L("session_meta","\"id\":\"sub\",\"parent_thread_id\":\"main\",\"thread_source\":\"subagent\"",0)+started+usage("sub","fp_X"));
        var reader=new Catalog(home);
        reader.Refresh("main");
        Func<View> read=()=>reader.Read("",day,"main");
        var first=read();
        Check(!first.FingerprintChanged&&first.Agents.Single().Running,"initial foreground routes");
        File.AppendAllText(child,usage("sub","fp_Y").TrimEnd());
        Check(!reader.RefreshRoute(first,"main"),"partial line not used in early check");
        File.AppendAllText(child,"\n");
        Check(!reader.RefreshRoute(first,"other")&&!reader.RefreshRoute(reader.Read("main",day,"main"),"main"),"visible conversation only");
        Check(reader.RefreshRoute(first,"main")&&!first.FingerprintChanged,"child change before catalog scan, immutable previous view");
        var next=read();
        Check(next.FingerprintChanged&&!next.Alert&&next.Agents.Single().Check.Turn.Change.From=="fp_X","child stamp alert");
        File.AppendAllText(main,usage("main","fp_B"));
        Check(reader.RefreshRoute(next,"main")&&read().Current.Route.Change.From=="fp_A","main change before catalog scan");
        File.AppendAllText(main,L("model_rerouted","\"turn_id\":\"t\",\"thread_id\":\"main\",\"from_model\":\"gpt-test\",\"to_model\":\"gpt-other\"",6));
        Check(reader.RefreshRoute(next,"main")&&read().MainRoute.Turn.Redirected,"direct route event reaches incremental reader");
        Check(reader.Refresh("main")&&!reader.Refresh("main"),"early reads have one pending normal update");
        File.AppendAllText(main,Msg("task_complete","\"turn_id\":\"t\",\"duration_ms\":4500",7));
        Check(!reader.RefreshRoute(next,"main")&&reader.Refresh("main")&&!read().Current.Running&&
            read().Current.Sum.Total==240,"deferred usage and completion, no double counting");
        var clock=Stopwatch.StartNew();
        for(int i=0;i<100;i++)Check(!reader.RefreshRoute(next,"main"),"idle fast check");
        Console.WriteLine("PASS | foreground route updates before catalog scan, partial records, child and manual isolation, 100 idle checks {0} ms",clock.ElapsedMilliseconds);
    }
    public static void Tests() {
        string dir=Path.Combine(Path.GetTempPath(),"pulse-test-"+Guid.NewGuid().ToString("N")),d=Path.Combine(dir,"sessions");
        Directory.CreateDirectory(d);
        try{
            string a=Path.Combine(d,"rollout-a.jsonl"),b=Path.Combine(d,"rollout-b.jsonl"),c=Path.Combine(d,"rollout-c.jsonl");
            string meta=L("session_meta","\"creator_account_id\":\"a\",\"id\":\"one\",\"thread_source\":\"user\"",0);
            string full=meta+Msg("task_started","\"model_context_window\":1000",1)+Msg("item_completed","\"item\":{\"type\":\"Reasoning\",\"text\":\""+new string('a',210000)+"\"},\"started_at_ms\":1797163202000",3)+Record("a1",4);
            string q=Msg("token_count","\"info\":{\"model_context_window\":1000,\"total_token_usage\":{\"total_tokens\":120},\"last_token_usage\":{\"input_tokens\":100,\"cached_input_tokens\":80,\"output_tokens\":20}},\"rate_limits\":{\"limit_id\":\"codex\",\"primary\":{\"used_percent\":20.5,\"window_minutes\":300},\"secondary\":{\"used_percent\":80,\"window_minutes\":10080}}",5);
            File.WriteAllText(a,full+q+q+Record("a1",6)+Record("a2",8).TrimEnd());
            File.WriteAllText(b,meta.Replace("one","two").Replace("\"a\"","\"b\"")+Record("b1",2));
            File.WriteAllText(c,meta.Replace("one","three").Replace("\"user\"","\"subagent\"")+meta.Replace("\"a\"","\"b\"")+Record("a1",9)+Record("a3",10));
            Catalog reader=new Catalog(dir);reader.Refresh();
            DateTime dt=DateTimeOffset.Parse("2026-12-13T12:00:08Z").LocalDateTime;
            View v=reader.Read("",dt);
            Check(v.Current.Id=="one"&&v.Current.Sum.Total==120&&v.Current.Sum.Hit==80,"active session, cache and dedup");
            Check(v.Current.Samples[0].Speed==10,"generation time");
            Check(v.Today.Total==120&&v.Month.Total==120&&v.AccountToday.Total==240&&v.AccountMonth.Total==240&&v.Choices.Count==1,"account and nested sessions");
            Check(v.Quota.Values.Count==2&&v.Quota.Values[0].Remaining==79.5,"limits");
            Check(!reader.Refresh(),"partial line stays pending");
            File.AppendAllText(a,"\n"+Msg("task_complete","\"duration_ms\":9000,\"time_to_first_token_ms\":300",11));
            Check(reader.Refresh(),"append");
            v=reader.Read("one",dt);
            Check(v.Manual&&v.Today.Total==240&&v.AccountToday.Total==360&&v.Current.Sum.Total==240&&v.Current.FinishedOutput==40&&v.Current.Ttft.Single()==300,"incremental finalization");
            Check(reader.Read("",dt.AddMonths(1)).Month.Total==0,"month rollover");
            using(var writer=new FileStream(a,FileMode.Append,FileAccess.Write,FileShare.ReadWrite)){
                byte[] line=Encoding.UTF8.GetBytes(Record("a3",12));
                writer.Write(line,0,line.Length-1);writer.Flush();
                Check(!reader.Refresh("one"),"open writer partial record");
                writer.WriteByte(10);writer.Flush();
                Check(reader.Refresh("one")&&reader.Read("one",dt).Current.Sum.Total==360,"visible append before close");
            }
            var midnight=dt.Date;
            Func<string,DateTime,string> stamp=(id,local)=>Record(id,0).Replace("2026-12-13T12:00:00.000Z",
                local.ToUniversalTime().ToString("yyyy-MM-dd'T'HH:mm:ss.fff'Z'",CultureInfo.InvariantCulture));
            var month=midnight.AddDays(1-midnight.Day);
            File.WriteAllText(c,"");
            Check(reader.Refresh()&&reader.Read("one",dt).AccountMonth.Total==360,"reset truncated child");
            File.WriteAllText(c,meta.Replace("one","three").Replace("\"user\"","\"subagent\"")+
                stamp("old",month.AddMilliseconds(-1))+stamp("first",month)+stamp("last",midnight.AddMilliseconds(-1))+
                stamp("today",midnight)+stamp("tomorrow",midnight.AddDays(1)));
            Check(reader.Refresh(),"updated child");
            v=reader.Read("one",dt);
            Check(v.AccountToday.Total==480&&v.AccountMonth.Total==720,"local month and day boundaries");
            File.Delete(c);
            Check(reader.Refresh()&&reader.Read("one",dt).AccountMonth.Total==360,"remove old file");
            File.WriteAllText(a,meta+q+q);reader.Refresh();v=reader.Read("",dt);
            Check(v.Current.Sum.Total==120&&v.Current.Window==1000,"legacy counts and truncated logs");
            FastRouteChecks(dir,a,c);
            Console.WriteLine("PASS | complete / partial / long lines, timestamps, rates, limits, dedup, mixed accounts, nested sessions, rollover, truncation, legacy records");
        }finally{
            foreach(string f in new[]{"rollout-a.jsonl","rollout-b.jsonl","rollout-c.jsonl"})File.Delete(Path.Combine(d,f));
            Directory.Delete(d);Directory.Delete(dir);
        }
    }
    public static void Report(View v){
        Log l=v.Current;
        if(l==null){Console.WriteLine("no sessions");return;}
        Console.WriteLine("files {0}, errors {1}, selectable {2}, latest {3}, model {4}, responses {5}, tools {6}, replies {7}, user {8}, ttft {9}, limits {10}", v.Files,v.Errors,v.Choices.Count,l.Id.Substring(0,8),l.Model,l.Samples.Count,l.Tools,l.Replies,l.Users,l.Ttft.Count,v.Quota==null?"-":string.Join(",",v.Quota.Values.Select(x=>x.Minutes+"="+x.Remaining)));
        Console.WriteLine("asof {0}, session {1}, input {2}, cached {3}, out {4}, context {5}/{6}, day {7}, month {8}, timed {9}",l.At,l.Sum.Total,l.Sum.Input,l.Sum.Cached,l.Sum.Output,l.Context,l.Window,v.Today.Total,v.Month.Total,l.Samples.Count(x=>x.Speed>0));
    }
#if CHECK
    static void Main(){
        Tests();LogLocations();Navigation();InteractionChecks.Run();ForecastTests();TrendTests();RoutingChecks.Run();
        var sw=Stopwatch.StartNew();var catalog=new Catalog(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile),".codex"));
        catalog.Refresh();Report(catalog.Read("",DateTime.Now));Console.WriteLine("first scan ms "+sw.ElapsedMilliseconds);
        sw.Restart();for(int i=0;i<10;i++)catalog.Refresh();Console.WriteLine("poll ms "+sw.Elapsed.TotalMilliseconds/10);
        Live(catalog);RoutingChecks.Live(catalog);
    }
#endif
}
}
