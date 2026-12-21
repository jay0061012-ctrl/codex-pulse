using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text;

namespace Pulse {
// One pool for one desktop window. A pin belongs to the chat it was
// made from, so A -> B -> A cannot apply A's selection to B.
internal sealed class ConversationPool {
    readonly List<string> visits=new List<string>();
    readonly Dictionary<string,string> pins=new Dictionary<string,string>();
    public void Visit(string thread){
        if(string.IsNullOrEmpty(thread))return;
        lock(visits){
            visits.Remove(thread);visits.Insert(0,thread);
        }
    }
    public string[] Visited(){lock(visits)return visits.ToArray();}
    public void Pin(string route,string selected){
        if(route=="")return;
        lock(visits){
            string key=route??"standalone";
            if(string.IsNullOrEmpty(selected))pins.Remove(key);
            else if(route==null||visits.Contains(selected))pins[key]=selected;
        }
    }
    public string Selection(string route){
        string id;
        lock(visits)return pins.TryGetValue(route??"standalone",out id)?id:"";
    }
}
// The desktop's sidebar owner follows navigation even if neither chat
// generates any new tokens. Its conversationId can be a client placeholder.
// Only ownerRoutePath identifies the local rollout for this window.
internal class DesktopRoutes {
    internal const string PackageFamily="OpenAI.Codex_2p2nqsd0c76g0";
    readonly string[] roots;
    int pid,focused,lastNav;
    DateTime discover,launched;
    string[][] groups=new string[0][];
    readonly Dictionary<string,long> offsets=new Dictionary<string,long>(StringComparer.OrdinalIgnoreCase);
    readonly Dictionary<int,string> windows=new Dictionary<int,string>();
    // A settings route and a new chat both have no thread id. Track the
    // page separately, per Electron window, without storing its query string.
    readonly HashSet<int> settings=new HashSet<int>();
    readonly HashSet<int> drafts=new HashSet<int>();
    readonly Dictionary<int,ConversationPool> pools=new Dictionary<int,ConversationPool>();
    readonly Dictionary<long,int> bindings=new Dictionary<long,int>();
    readonly byte[] buffer=new byte[65536];
    const int MaxBytes=4*1024*1024;
    // Packaged desktop logs may live in the per-user MSIX cache. Never scan
    // unrelated packages. An explicit directory still overrides all defaults.
    public DesktopRoutes(string directory=null):this(directory,Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData)){}
    internal DesktopRoutes(string directory,string local){
        roots=directory!=null?new[]{directory}:new[]{
            Path.Combine(local,"Packages",PackageFamily,"LocalCache","Local","Codex","Logs"),
            Path.Combine(local,"Codex","Logs")
        };
    }
    void Reset(int processId) {
        pid=processId;focused=lastNav=0;windows.Clear();bindings.Clear();pools.Clear();settings.Clear();drafts.Clear();
        offsets.Clear();groups=new string[0][];discover=launched=DateTime.MinValue;
        if(pid>0)try{using(var p=Process.GetProcessById(pid))launched=p.StartTime.ToUniversalTime().AddSeconds(-3);}catch{}
    }
    static string Field(string line,string key){
        int i=line.IndexOf(" "+key+"=",StringComparison.Ordinal);
        if(i<0)return "";
        i+=key.Length+2;int end=line.IndexOf(' ',i);
        return line.Substring(i,(end<0?line.Length:end)-i).TrimEnd('\r');
    }
    void Observe(string line){
        int window;
        if(line.IndexOf("received browser sidebar owner sync ",StringComparison.Ordinal)>=0){
            if(!int.TryParse(Field(line,"windowId"),out window)||window<1)return;
            string route=Field(line,"ownerRoutePath");
            if(route=="")return;
            string page=route.Split('?','#')[0];
            if(page=="/settings"||page.StartsWith("/settings/",StringComparison.Ordinal))settings.Add(window);
            else settings.Remove(window);
            if(page=="/"||page.StartsWith("/local/client-new-thread:",StringComparison.Ordinal))drafts.Add(window);
            else drafts.Remove(window);
            Guid id;
            string thread=route.StartsWith("/local/",StringComparison.Ordinal)&&
                Guid.TryParseExact(route.Substring(7).Split('?','#','/')[0],"D",out id)?id.ToString("D"):"";
            windows[window]=thread;lastNav=window;
            ConversationPool pool;
            if(!pools.TryGetValue(window,out pool))pools[window]=pool=new ConversationPool();
            pool.Visit(thread);
        }else if(line.IndexOf(" rendererWindowFocused=true",StringComparison.Ordinal)>=0&&
                 int.TryParse(Field(line,"rendererWindowId"),out window)&&window>0)focused=window;
    }
    void Discover(){
        discover=DateTime.UtcNow.AddSeconds(4);
        var found=new List<string[]>();
        foreach(string root in roots)try{
            if(!Directory.Exists(root))continue;
            var files=new DirectoryInfo(root).EnumerateFiles("codex-desktop-*-"+pid+"-t0-*.log",SearchOption.AllDirectories)
                .Where(f=>f.CreationTimeUtc>=launched).OrderByDescending(f=>f.CreationTimeUtc).Take(4)
                .Reverse().Select(f=>f.FullName).ToArray();
            if(files.Length>0)found.Add(files);
        }catch(IOException){}catch(UnauthorizedAccessException){}
        groups=found.ToArray();
    }
    // FileInfo can report the pre-flush file size while Electron has it open.
    // Commit only newline terminated records. Never persist desktop log text.
    void Tail(string path){
        using(var f=new FileStream(path,FileMode.Open,FileAccess.Read,FileShare.ReadWrite|FileShare.Delete)){
            long end=f.Length,pos;offsets.TryGetValue(path,out pos);
            if(end==pos)return;
            if(pos>end)pos=0;
            bool skip=end-pos>MaxBytes;
            if(skip)pos=end-MaxBytes;
            f.Position=pos;
            while(pos<end){
                int length=f.Read(buffer,0,(int)Math.Min(buffer.Length,end-pos));
                if(length<=0)break;
                int start=0,nl;
                while((nl=Array.IndexOf(buffer,(byte)10,start,length-start))>=0){
                    if(!skip&&nl>start)Observe(Encoding.UTF8.GetString(buffer,start,nl-start));
                    skip=false;start=nl+1;
                }
                if(start==0){
                    if(length<buffer.Length)break;
                    skip=true;start=length;
                }
                pos+=start;
                if(start<length)f.Position=pos;
            }
            offsets[path]=pos;
        }
    }
    // A Win32 HWND and an Electron windowId are different identifiers.
    // Remember their pairing across focus switches. An unfocused renderer
    // can emit background events without owning the visible conversation.
    public string Read(int processId,long hwnd){
        if(pid!=processId)Reset(processId);
        if(pid<=0||hwnd==0)return null; // standalone outside the desktop
        focused=lastNav=0;
        if(DateTime.UtcNow>=discover)Discover();
        int readable=0;
        // Use only one readable source, even when a junction aliases the two.
        foreach(var paths in groups){
            foreach(string path in paths)try{Tail(path);readable++;}catch(IOException){}catch(UnauthorizedAccessException){}
            if(readable>0)break;
        }
        if(readable==0){
            var retry=DateTime.UtcNow.AddSeconds(1);if(retry<discover)discover=retry;
            return "";
        }
        int owner;bindings.TryGetValue(hwnd,out owner);
        if(owner==0){
            var free=windows.Keys.Where(x=>!bindings.ContainsValue(x)).ToArray();
            if(free.Contains(focused))owner=focused;
            else if(free.Contains(lastNav))owner=lastNav;
            else if(free.Length==1)owner=free[0];
        }
        if(owner==0||!windows.ContainsKey(owner))return "";
        bindings[hwnd]=owner;
        return windows[owner];
    }
    public bool InSettings(long hwnd){
        int owner;
        return bindings.TryGetValue(hwnd,out owner)&&settings.Contains(owner);
    }
    public bool InDraft(long hwnd){
        int owner;
        return bindings.TryGetValue(hwnd,out owner)&&drafts.Contains(owner);
    }
    public ConversationPool Pool(long hwnd){
        int owner;ConversationPool pool;
        return bindings.TryGetValue(hwnd,out owner)&&pools.TryGetValue(owner,out pool)?pool:null;
    }
    public void ForgetClosed(Func<long,bool> isOpen){
        foreach(long h in bindings.Keys.Where(x=>!isOpen(x)).ToArray()){
            settings.Remove(bindings[h]);drafts.Remove(bindings[h]);pools.Remove(bindings[h]);windows.Remove(bindings[h]);bindings.Remove(h);
        }
    }
}
}
