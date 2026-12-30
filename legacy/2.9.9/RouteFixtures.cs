using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Web.Script.Serialization;

namespace Pulse {
internal static class RouteFixtures {
    const string Astra="gpt-6.3-astra", Sol="gpt-6.2-sol", Account="fixture-account";

    internal static string Build(string home,int count) {
        string dir=Directory.CreateDirectory(Path.Combine(home,"sessions")).FullName;
        string root=Guid.NewGuid().ToString(), rootTurn=Guid.NewGuid().ToString();
        var start=DateTimeOffset.UtcNow.AddSeconds(-8);
        var js=new JavaScriptSerializer();
        Func<string,string> file=id=>Path.Combine(dir,"rollout-"+id+".jsonl");
        Func<int,string,object,string> line=(ms,type,payload)=>js.Serialize(new {
            timestamp=start.AddMilliseconds(ms).UtcDateTime.ToString("yyyy-MM-dd'T'HH:mm:ss.fff'Z'",CultureInfo.InvariantCulture),type,payload
        });
        Func<int,object,string> msg=(ms,payload)=>line(ms,"event_msg",payload);
        Func<int,string,string,string,string> settings=(ms,id,model,effort)=>msg(ms,new {
            type="thread_settings_applied",thread_id=id,thread_settings=new {model,reasoning_effort=effort}
        });
        Func<int,string,string,string> begin=(ms,turn,model)=>msg(ms,new {
            type="task_started",turn_id=turn,root_turn_id=rootTurn,started_at=start.AddMilliseconds(ms).ToUnixTimeSeconds(),
            model_context_window=model==Astra?258400:475000
        });
        Func<int,string,string,string,string> context=(ms,turn,model,effort)=>line(ms,"turn_context",new {
            turn_id=turn,root_turn_id=rootTurn,model,effort
        });
        Func<int,string,string,string,string> record=(ms,id,turn,model)=>line(ms,"token_usage_record",new {
            thread_id=id,turn_id=turn,session_id=root,root_turn_id=rootTurn,response_id=Guid.NewGuid().ToString(),model,
            usage=new {input_tokens=100,cached_input_tokens=80,output_tokens=20,reasoning_output_tokens=5,total_tokens=120}
        });
        var parent=new List<string> {
            line(0,"session_meta",new {creator_account_id=Account,session_id=root,id=root,source="vscode",thread_source="user"}),
            begin(100,rootTurn,Astra),context(200,rootTurn,Astra,"max"),settings(300,root,Astra,"max"),
            record(1000,root,rootTurn,Astra)
        };
        // Forked histories include a copy of the parent turn with a synthetic abort.
        var history=new List<string>(parent) {msg(1100,new {type="turn_aborted",root_turn_id=rootTurn,turn_id=rootTurn,reason="interrupted"})};
        var completed=new List<string>();
        for(int i=0;i<count;i++){
            string id=Guid.NewGuid().ToString(),turn=Guid.NewGuid().ToString();
            string path="/root/"+(i==0?"review":i==1?"build":i==2?"verify":"worker-"+(i+1));
            string model=i==1?Astra:Sol, effort=i==1?"max":i==2?"medium":"low";
            Func<int,string,string> activity=(ms,kind)=>msg(ms,new {
                type="item_completed",thread_id=root,turn_id=rootTurn,
                item=new {type="SubAgentActivity",model=kind=="started"?model:null,reasoning_effort=kind=="started"?effort:null,
                    id=Guid.NewGuid().ToString(),kind,agent_thread_id=id,agent_path=path}
            });
            parent.Add(activity(1500+i,"started"));
            if(i==2)continue;
            string applied=i==1?"high":effort;
            var spawn=new {parent_thread_id=root,depth=1,agent_path=path};
            var child=new List<string> {
                line(1500+i,"session_meta",new {creator_account_id=Account,session_id=root,id,forked_from_id=root,parent_thread_id=root,
                    source=new {subagent=new {thread_spawn=spawn}},thread_source="subagent",agent_path=path,
                    subagent_history_start_ordinal=1+history.Count})
            };
            child.AddRange(history);
            child.Add(settings(2000+i,id,model,applied));
            child.Add(begin(2400+i,turn,model));
            child.Add(context(2700+i,turn,model,applied));
            child.Add(record(4000+i,id,turn,Sol));
            if(i!=1){
                child.Add(msg(4800+i,new {type="task_complete",root_turn_id=rootTurn,turn_id=turn,duration_ms=2400}));
                completed.Add(activity(5000+i,"completed"));
            }
            File.WriteAllLines(file(id),child);
        }
        parent.AddRange(completed);
        parent.Add(record(6000,root,rootTurn,Astra));
        File.WriteAllLines(file(root),parent);
        return root;
    }
}
}
