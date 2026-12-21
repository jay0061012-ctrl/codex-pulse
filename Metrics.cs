using System;
using System.Collections.Generic;
using System.Linq;
using System.Text;
using System.Globalization;
using System.IO;
using System.Web.Script.Serialization;
using System.Security.Cryptography;
using Map = System.Collections.Generic.Dictionary<string, object>;

namespace Pulse {
internal static class Json {
    static JavaScriptSerializer js = new JavaScriptSerializer();
    public static Map Parse(string s){ return js.Deserialize<Map>(s); }
    public static object Val(this Map d, string key) {
        object v; return d!=null && d.TryGetValue(key,out v) ? v : null;
    }
    public static Map Obj(this Map d,string key){return d.Val(key) as Map;}
    public static long N(this Map d,string key) {long v;return long.TryParse(Convert.ToString(d.Val(key),CultureInfo.InvariantCulture),out v)?v:0;}
    public static string S(this Map d,string key){return d.Val(key) as string ?? "";}
    public static string Field(string s, string key, int start=0){
        int i=s.IndexOf("\""+key+"\"",start,StringComparison.Ordinal);
        if(i<0)return ""; i=s.IndexOf(':',i+key.Length+2)+1;
        if(i<=0)return ""; while(i<s.Length && char.IsWhiteSpace(s[i]))i++;
        if(i>=s.Length)return "";
        if(s[i]=='"'){int end=s.IndexOf('"',++i);return end>i?s.Substring(i,end-i):"";}
        int j=i;while(j<s.Length && s[j]>='0' && s[j]<='9')j++;
        return s.Substring(i,j-i);
    }
    public static long Num(string s,string key,int start=0){long n;long.TryParse(Field(s,key,start),out n);return n;}
    public static string Account(string s){
        string x=Field(s,"creator_account_id")+"|"+Field(s,"creator_user_id");
        using(var sha=SHA256.Create()) return Convert.ToBase64String(sha.ComputeHash(Encoding.UTF8.GetBytes(x)));
    }
}
internal class Tokens {
    public long Input,Cached,Output,Reason;
    public long Total {get{return Input+Output;}}
    public long Uncached {get{return Input-Cached;}}
    public Tokens Copy(){return (Tokens)MemberwiseClone();}
    public double Hit {get{return Input>0?100.0*Cached/Input:-1;}}
    public Tokens(){}
    public Tokens(Map m){
        Input=Math.Max(0,m.N("input_tokens")); Output=Math.Max(0,m.N("output_tokens"));
        Cached=Math.Min(Input,Math.Max(0,m.N("cached_input_tokens")));
        Reason=Math.Min(Output,Math.Max(0,m.N("reasoning_output_tokens")));
    }
    public void Add(Tokens a) {Input+=a.Input;Output+=a.Output;Cached+=a.Cached;Reason+=a.Reason;}
}
internal class Sample {
    public long At; public string Id; public Tokens T; public double Seconds; public bool Wait;
    public double Speed {get{return Seconds>0?T.Output/Seconds:0;}}
}
internal class WindowLimit {
    public long Minutes, Reset; public double Remaining;
}
internal class Limits {
    public long At; public string Plan;
    public List<WindowLimit> Values=new List<WindowLimit>();
    public Limits(Map q,long at){
        At=at;Plan=q.S("plan_type");
        foreach(string key in new[]{"primary","secondary"}){
            Map m=q.Obj(key);if(m==null||m.N("window_minutes")<1||m.Val("used_percent")==null)continue;
            double used=Convert.ToDouble(m.Val("used_percent"),CultureInfo.InvariantCulture);
            Values.Add(new WindowLimit{Minutes=m.N("window_minutes"),Reset=m.N("resets_at"),Remaining=Math.Max(0,Math.Min(100,100-used))});
        }
    }
}
internal partial class Log {
    public string FilePath, Id="", Account="", Model="", Title="", Effort="";
    public bool Archived,Child,Cli,Running;
    public long Offset,At,Context,Window,Started,Elapsed,FinishedOutput;
    public int Commands,Mcp,Other,Replies,Users,Thinking,Turns,Completed,Errors;
    public int Tools {get{return Commands+Mcp+Other;}}
    public int Steps {get{return Tools+Replies+Users+Thinking;}}
    public List<Sample> Samples=new List<Sample>();
    public List<long> Ttft=new List<long>();
    public Limits Quota;
    public int Compressions;
    public List<Reading> Weekly=new List<Reading>();
    public Tokens Sum=new Tokens(), Last=new Tokens();
    public double GenSeconds,GenOutput;
    public string Label {get{return Title!=""?Title:(Model==""?"Codex":Model)+" · "+(Id.Length>8?Id.Substring(0,8):Id);}}
    long boundary, modelStart, turnOutput, lastCumulative, lastEvent, startedWindow;
    HashSet<string> seen=new HashSet<string>();
    bool records;
    public Log Snapshot(){
        Log result=(Log)MemberwiseClone();
        result.Sum=Sum.Copy();result.Last=Last.Copy();result.Samples=new List<Sample>(Samples);
        result.Ttft=new List<long>(Ttft);
        result.Weekly=null;
        result.Route=Route.Copy();result.Dispatches=null;
        return result;
    }
    // A turn reports its capacity before its model. Don't combine a new
    // model with the capacity or last request from the preceding model.
    void Identify(string model){
        if(model=="")return;
        if(Model!=""&&model!=Model){
            Window=startedWindow;Context=0;Last=new Tokens();
        }
        if(startedWindow>0)Window=startedWindow;
        startedWindow=0;Model=model;
    }
    public void Line(string s) {
        int p=s.IndexOf("\"payload\"",StringComparison.Ordinal); if(p<0)return;
        string kind=Json.Field(s,"type");
        if(kind=="world_state")return;
        if(kind=="response_item"){
            if(Running&&Json.Field(s,"type",p)=="configuration_update"){
                string effort=Json.Parse(s).Obj("payload").Obj("reasoning").S("effort");
                if(effort!=""){Route.Update=ModelChoice.FromRequest("",effort);Effort=Route.Config.Effort;}
            }
            return;
        }
        string type=kind=="event_msg"?Json.Field(s,"type",p):kind;
        if(type=="session_meta"){
            // Spawned logs may contain another copied session_meta from their parent.
            if(Account!="")return;
            Account=Json.Account(s);Id=Json.Field(s,"id",p);
            string source=Json.Field(s,"source",p),sub=Json.Field(s,"thread_source",p);
            Child=(sub!=""&&sub!="user"&&sub!="agent_created_thread")||s.IndexOf("\"subagent\":",StringComparison.Ordinal)>=0;
            if(Child){
                ParentId=Json.Field(s,"parent_thread_id",p);AgentPath=Json.Field(s,"agent_path",p);
                HistoryLines=Json.Num(s,"subagent_history_start_ordinal",p);
            }
            Cli=source=="exec"||source=="cli"; return;
        }
        if(type=="turn_context"){
            if(!Belongs(Json.Field(s,"turn_id",p)))return;
            var choice=new ModelChoice(Json.Field(s,"model",p),Json.Field(s,"effort",p));
            Route.Configure(choice,true);Identify(choice.Model);Effort=Route.Config.Effort;return;
        }
        if(type=="thread_settings_applied"){
            ApplySettings(Json.Parse(s).Obj("payload"));return;
        }
        if(type=="model_reroute"||type=="model_rerouted"){
            var ev=Json.Parse(s).Obj("payload");
            if(!Belongs(ev.S("turn_id"))||ev.S("thread_id")!=""&&ev.S("thread_id")!=Id)return;
            Route.Redirected=true;
            DateTimeOffset routed;
            if(DateTimeOffset.TryParse(Json.Field(s,"timestamp"),CultureInfo.InvariantCulture,DateTimeStyles.AssumeUniversal,out routed))
                Route.RedirectAt=routed.ToUnixTimeMilliseconds();
            Route.From=new ModelChoice(ev.S("from_model"),"");
            Route.To=new ModelChoice(ev.S("to_model"),"");
            return;
        }
        if(type!="task_started"&&type!="task_complete"&&type!="turn_aborted"&&type!="item_completed"&&type!="token_usage_record"&&type!="token_count"&&type!="compacted")return;
        DateTimeOffset stamp;
        if(!DateTimeOffset.TryParse(Json.Field(s,"timestamp"),CultureInfo.InvariantCulture,DateTimeStyles.AssumeUniversal,out stamp))return;
        if((type=="turn_aborted"||type=="task_complete")&&!Belongs(Json.Field(s,"turn_id",p)))return;
        long at=stamp.ToUnixTimeMilliseconds();
        Map data=null;
        if(type=="token_usage_record"){
            data=Json.Parse(s).Obj("payload");
            if(data.S("thread_id")!=""&&data.S("thread_id")!=Id)return;
        }
        At=Math.Max(at,At);
        if(type=="task_started") {
            BeginRoute(s,p,at);Effort=Route.Applied.Effort;
            Turns++;Running=true;Started=boundary=at;modelStart=turnOutput=0;
            startedWindow=Json.Num(s,"model_context_window",p);
            if(Route.Applied.Model!="")Identify(Route.Applied.Model);
            if(Model==""&&startedWindow>0)Window=startedWindow;
            return;
        }
        if(type=="turn_aborted"){Running=false;EndState="已中断";return;}
        if(type=="compacted"){if(kind=="compacted")Compressions++;Context=0;Last=new Tokens();modelStart=0;boundary=at;return;}
        if(type=="task_complete"){
            Running=false;EndState="已完成";long duration=Json.Num(s,"duration_ms",p),ttft=Json.Num(s,"time_to_first_token_ms",p);
            if(ttft>0)Ttft.Add(ttft);
            if(duration>0&&turnOutput>0){Elapsed+=duration;FinishedOutput+=turnOutput;}
            Completed++;return;
        }
        if(type=="item_completed"){
            int pos=s.IndexOf("\"item\"",p,StringComparison.Ordinal);if(pos<0)return;
            string item=Json.Field(s,"type",pos);
            if(item=="SubAgentActivity"){Activity(Json.Parse(s).Obj("payload"),at);return;}
            if(item=="UserMessage"){Users++;return;}
            if(item=="Reasoning"||item=="AgentMessage"){
                if(item=="AgentMessage")Replies++;else Thinking++;
                long t=Json.Num(s,"started_at_ms",pos);
                if(t>=boundary&&t>0&&t<=at&&(modelStart==0||t<modelStart))modelStart=t;
            }else if(item=="CommandExecution"||item=="FileChange"){Commands++;boundary=at;}
            else if(item=="McpToolCall"){Mcp++;boundary=at;}
            else if(item=="Extension"||item.EndsWith("Call")||item=="WebSearch"||item=="ImageGeneration"||item=="ImageView"){Other++;boundary=at;}
            return;
        }
        if(data==null)data=Json.Parse(s).Obj("payload");
        if(type=="token_usage_record"){
            if(data.Obj("usage")==null)return;
            if(!records&&Samples.Count>0) { Samples.Clear();Sum=new Tokens();GenOutput=GenSeconds=turnOutput=0;seen.Clear(); }
            records=true;
            string id=data.S("response_id");
            if(id!=""&&seen.Contains(id))return;
            bool current=Belongs(data.S("turn_id"));
            if(current){
                RecordResponse(data,at);
                Identify(data.S("model"));
            }
            Add(new Tokens(data.Obj("usage")),id,at,current);
        }else{
            Map q=data.Obj("rate_limits"),info=data.Obj("info");
            if(q!=null&&(q.S("limit_id")=="codex"||q.S("limit_id")=="")){
                Limits l=new Limits(q,at);if(l.Values.Count>0)Quota=l;
                foreach(var x in l.Values)if(x.Minutes==10080&&x.Reset>0)
                    Weekly.Add(new Reading{At=at/1000,Reset=x.Reset,Used=100-x.Remaining});
            }
            if(info!=null) {
                long w=info.N("model_context_window");if(w>0){Window=w;startedWindow=0;}
                Tokens last=new Tokens(info.Obj("last_token_usage"));
                long total=info.Obj("total_token_usage").N("total_tokens");
                if(!records && total>lastCumulative && last.Total>0)Add(last,Id+"-"+total,at);
                if(last.Total>0 && (!records||last.Total==Last.Total)) Context=last.Total;
                lastCumulative=total;
            }
            if(modelStart==0)boundary=at;
        }
    }
    void Add(Tokens t,string id,long at,bool current=true) {
        if(id=="")id=Id+":"+at;
        if(!seen.Add(id))return;
        long from=modelStart>0?modelStart:boundary;
        double sec=from>0&&(at-from)>=150&&from>=lastEvent?(at-from)/1000.0:0;
        if(t.Output==0||!current)sec=0;
        Sample v=new Sample{At=at,T=t,Id=id,Seconds=sec,Wait=modelStart==0};
        Samples.Add(v);Sum.Add(t);
        if(!current)return;
        Last=t;Context=t.Total;turnOutput+=t.Output;
        if(sec>0){GenSeconds+=sec;GenOutput+=t.Output;}
        boundary=lastEvent=at;modelStart=0;
    }

    // Read only complete UTF-8 lines. Bound storage even for inline screenshots.
    public bool Update(byte[] buf,byte[] line) {
        using(var f=new FileStream(FilePath,FileMode.Open,FileAccess.Read,FileShare.ReadWrite|FileShare.Delete,65536,FileOptions.SequentialScan)){
            f.Position=Offset;long pos=Offset,end=f.Length,start=Offset;int have=0,n;
            while(pos<end&&(n=f.Read(buf,0,(int)Math.Min(buf.Length,end-pos)))>0) {
                int i=0;
                while(i<n) {
                    int e=Array.IndexOf(buf,(byte)10,i,n-i);
                    int len=(e<0?n:e)-i,copy=Math.Min(len,line.Length-have);
                    if(copy>0)Buffer.BlockCopy(buf,i,line,have,copy);have+=copy;
                    if(e<0)break;
                    // The fork boundary is a physical line ordinal, including
                    // unparsed messages and tool outputs, even across polls.
                    LineNumber++;
                    if(have>0&&LineNumber>HistoryLines) {
                        try{
                            string prefix=Encoding.UTF8.GetString(line,0,Math.Min(170,have));
                            if(prefix.Contains("\"session_meta\"")||prefix.Contains("\"turn_context\"")||prefix.Contains("\"event_msg\"")||prefix.Contains("\"token_usage_record\"")||prefix.Contains("\"compacted\"")||prefix.Contains("\"configuration_update\"")||prefix.Contains("\"model_reroute")){
                                string data=have<=170?prefix:Encoding.UTF8.GetString(line,0,have);
                                bool meta=prefix.Contains("\"session_meta\"");
                                if(pos+e-Offset>have && (meta||prefix.Contains("\"item_completed\"")||prefix.Contains("\"task_complete\""))){
                                    long back=f.Position;int tail=(int)Math.Min(meta?2048:230,pos+e-Offset-have);
                                    f.Position=pos+e-tail;int k=f.Read(line,0,tail);f.Position=back;
                                    data+=Encoding.UTF8.GetString(line,0,k);
                                }
                                Line(data);
                            }
                        }catch(Exception){Errors++;}
                    }
                    Offset=pos+e+1; have=0;i=e+1;
                }
                pos+=n;
            }
            return Offset!=start;
        }
    }
}
internal partial class View {
    public Week Forecast;
    public Lazy<Dictionary<DateTime,List<double>>> QuotaTrend;
    public Log Current; public Limits Quota; public int Errors,Files;
    public Tokens Today=new Tokens(),Month=new Tokens();
    public Tokens AccountToday=new Tokens(),AccountMonth=new Tokens();
    public SortedDictionary<DateTime,Tokens> Days=new SortedDictionary<DateTime,Tokens>();
    public List<Log> Choices=new List<Log>();
    public bool Manual,Desktop;
    public string Scope { get{return Manual?"已锁定会话":Desktop?(Current==null?"等待当前对话":"当前对话"):"最近活动";} }
    public DateTime Date;
}
internal class Catalog {
    public string Home;
    Dictionary<string,Log> logs=new Dictionary<string,Log>(StringComparer.OrdinalIgnoreCase);
    byte[] buf=new byte[131072],line=new byte[16384];
    public int Errors;
    long lastIndex;
    Dictionary<string,string> titles=new Dictionary<string,string>();
    public Catalog(string home){Home=home;}
    bool pendingRefresh;
    int agentCursor;
    // Reuse the foreground navigation tick. Read only appended complete
    // lines of known rollouts and leave discovery to the normal catalog scan.
    // All access occurs on the same serialized reader as Refresh().
    internal bool RefreshRoute(View shown,string route){
        if(shown==null||shown.Manual||shown.Current==null||string.IsNullOrEmpty(route)||shown.Current.Id!=route)return false;
        bool changed=ReadRoute(shown.Current.FilePath,route);
        int count=shown.Agents.Count,budget=8;
        for(int n=0;n<count&&budget>0;n++){
            if(agentCursor>=count)agentCursor=0;
            var agent=shown.Agents[agentCursor++];
            if(!agent.Running||agent.FilePath==null)continue;
            budget--;
            changed|=ReadRoute(agent.FilePath,agent.Id);
        }
        return changed;
    }
    bool ReadRoute(string path,string id){
        Log log;
        if(path==null||!logs.TryGetValue(path,out log)||log.Id!=id||log.Archived)return false;
        try{
            if(new FileInfo(path).Length<=log.Offset)return false;
            var before=log.Route;
            string previous=before.Reply.Model;
            long redirected=before.RedirectAt;
            var change=before.Change;
            if(!log.Update(buf,line))return false;
            // Even an append without routing evidence must reach the next
            // regular refresh, since we already advanced the file offset.
            pendingRefresh=true;
            return before!=log.Route||before.Reply.Model!=previous||before.RedirectAt!=redirected||before.Change!=change;
        }catch(IOException){return false;}catch(UnauthorizedAccessException){return false;}
    }
    public bool Refresh(string visibleId=null){
        int oldErrors=Errors;Errors=0;bool changed=pendingRefresh;pendingRefresh=false;
        HashSet<string> paths=new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach(string dir in new[]{"sessions","archived_sessions"}){
            string path=Path.Combine(Home,dir);if(!Directory.Exists(path))continue;
            try{
                foreach(var file in new DirectoryInfo(path).EnumerateFiles("rollout-*.jsonl",SearchOption.AllDirectories)) {
                    string f=file.FullName;
                    paths.Add(f);
                    try {
                        Log l;logs.TryGetValue(f,out l);
                        // Reuse directory metadata for history. An open writer's
                        // directory entry may lag behind on Windows.
                        if(l==null||l.Running||l.Id==visibleId||l.Offset==0||file.Length!=l.Offset)file.Refresh();
                        long size=file.Length;
                        if(l==null||size<l.Offset) {l=new Log{FilePath=f,Archived=dir!="sessions"};logs[f]=l;changed=true;}
                        if(size>l.Offset)changed|=l.Update(buf,line);
                    } catch(IOException){Errors++;}catch(UnauthorizedAccessException){Errors++;}
                }
            }catch(Exception){Errors++;}
        }
        foreach(string f in logs.Keys.Where(k=>!paths.Contains(k)).ToArray()){logs.Remove(f);changed=true;}
        string index=Path.Combine(Home,"session_index.jsonl");
        try{
            if(File.Exists(index)&&lastIndex!=new FileInfo(index).Length) {
                using(var fs=new FileStream(index,FileMode.Open,FileAccess.Read,FileShare.ReadWrite|FileShare.Delete))
                using(var sr=new StreamReader(fs)){
                    titles.Clear();string s;
                    while((s=sr.ReadLine())!=null)try{Map d=Json.Parse(s);string name=d.S("thread_name").Replace("\n"," ").Trim();if(name!="")titles[d.S("id")]=name.Length<=70?name:name.Substring(0,70);}catch{}
                    lastIndex=fs.Length;changed=true;
                }
            }
        }catch(IOException){}
        return changed||oldErrors!=Errors;
    }
    public View ForPanel(ConversationPool pool,DateTime now,string route){
        if(pool==null)return new View{Desktop=true,Date=now.Date};
        return Read(pool.Selection(route),now,route,route==null?null:pool.Visited());
    }
    public View Read(string selected,DateTime now,string route=null,string[] visited=null) {
        // null means standalone. For an unknown desktop route never show
        // another conversation merely because it is still writing tokens.
        View v=new View{Date=now.Date,Desktop=route!=null,Files=logs.Count};
        List<Log> chats=logs.Values.Where(x=>!x.Child&&!x.Archived&&x.At>0).OrderByDescending(x=>x.At).ToList();
        Log visible=string.IsNullOrEmpty(route)?null:logs.Values.FirstOrDefault(x=>!x.Child&&!x.Cli&&x.Id==route&&x.At>0);
        if(visited!=null&&visible==null)return v;
        if(visible!=null&&visible.Archived)chats.Insert(0,visible);
        Log recent=chats.FirstOrDefault(x=>!x.Cli)??chats.FirstOrDefault();
        if(recent==null)return v;
        string account=(visible??recent).Account;
        v.Choices=chats.Where(x=>x.Account==account&&!x.Cli).ToList();
        if(visited!=null){
            var rank=new Dictionary<string,int>();
            for(int i=0;i<visited.Length;i++)rank[visited[i]]=i;
            if(visible!=null)rank[visible.Id]=-1;
            v.Choices=v.Choices.Where(x=>rank.ContainsKey(x.Id)).OrderBy(x=>rank[x.Id]).ToList();
        }else if(v.Choices.Count==0)v.Choices.Add(recent);
        foreach(Log l in v.Choices){string t;if(titles.TryGetValue(l.Id,out t))l.Title=t;}
        Log chosen=string.IsNullOrEmpty(selected)?null:v.Choices.FirstOrDefault(x=>x.Id==selected);
        v.Manual=chosen!=null;
        Log resolved=chosen??(v.Desktop?visible:recent);
        if(resolved!=null)v.Current=resolved.Snapshot();
        v.Choices=v.Choices.Select(x=>new Log{Title=x.Title,Id=x.Id,At=x.At,Model=x.Model,Sum=x.Sum.Copy(),Completed=x.Completed}).ToList();
        HashSet<string> ids=new HashSet<string>();
        if(resolved==null)return v;
        v.Errors=resolved.Errors;
        v.CollectAgents(resolved,logs.Values,new DateTimeOffset(now).ToUnixTimeMilliseconds());
        // Session charts always use this rollout's own de-duplicated
        // responses. Another window may report the same response ID.
        foreach(Sample s in resolved.Samples){
            DateTime date=DateTimeOffset.FromUnixTimeMilliseconds(s.At).LocalDateTime.Date;
            if(date.Year!=now.Year||date.Month!=now.Month||date>now.Date)continue;
            if(date==now.Date)v.Today.Add(s.T);
            v.Month.Add(s.T);Tokens t;
            if(!v.Days.TryGetValue(date,out t)){t=new Tokens();v.Days[date]=t;}
            t.Add(s.T);
        }
        // Cross-chat totals only appear under explicitly shared account details.
        long monthStart=new DateTimeOffset(new DateTime(now.Year,now.Month,1)).ToUnixTimeMilliseconds();
        long today=new DateTimeOffset(now.Date).ToUnixTimeMilliseconds();
        long tomorrow=new DateTimeOffset(now.Date.AddDays(1)).ToUnixTimeMilliseconds();
        foreach(Log l in logs.Values.Where(l=>l.Account==account)){
            if(l.Quota!=null&&(v.Quota==null||l.Quota.At>v.Quota.At))v.Quota=l.Quota;
            if(l.At<monthStart)continue;
            foreach(Sample s in l.Samples){
                if(s.At<monthStart||s.At>=tomorrow||!ids.Add(s.Id))continue;
                if(s.At>=today)v.AccountToday.Add(s.T);
                v.AccountMonth.Add(s.T);
            }
        }
        // Previous calendar week plus enough history to establish its first
        // weekly counter baseline. Never enumerate live log lists on the UI thread.
        long at=new DateTimeOffset(now).ToUnixTimeSeconds();
        long since=new DateTimeOffset(Week.FirstDay(now,true)).ToUnixTimeSeconds()-7*86400L-60;
        var history=logs.Values.Where(x=>x.Account==account&&x.At>=since*1000).SelectMany(x=>x.Weekly)
            .Where(p=>p.At>=since&&p.At<=at).ToArray();
        if(history.Length>0)v.QuotaTrend=new Lazy<Dictionary<DateTime,List<double>>>(()=>Week.Trend(history,at));
        if(v.Quota!=null)v.Forecast=Week.Build(history,v.Quota.Values.FirstOrDefault(x=>x.Minutes==10080),at);
        return v;
    }
}
}
