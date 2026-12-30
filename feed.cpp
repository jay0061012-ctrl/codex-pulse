#include "feed.hpp"
#include "layout.hpp"
#include "side_route.hpp"

namespace pulse {
Feed::Feed(const std::wstring& root,HWND to,UINT msg):home(root),target(to),message(msg),worker([this]{run();}){}
Feed::~Feed(){
    {std::lock_guard hold(lock);stopping=true;}
    changed.notify_one();
    if(worker.joinable())worker.join();
}
bool Feed::request(Request req){
    std::lock_guard hold(lock);
    if(stopping||busy)return false;
    queued=std::make_unique<Request>(std::move(req));busy=true;
    changed.notify_one();return true;
}
std::unique_ptr<Update> Feed::take(){
    std::lock_guard hold(lock);
    if(ready)busy=false;
    return std::move(ready);
}
void Feed::run(){
    std::unique_ptr<Catalog> db;
    std::unordered_map<DWORD,DesktopRoutes> routes;
    auto local=std::make_shared<ConversationPool>();
    uint64_t nextFull=0;
    int64_t minute=0;
    while(true){
        std::unique_ptr<Request> q;
        {
            std::unique_lock hold(lock);
            changed.wait(hold,[&]{return stopping||queued;});
            if(stopping)return;
            q=std::move(queued);
        }
        auto u=std::make_unique<Update>();
        u->revision=q->revision;u->host=q->host;u->pid=q->pid;u->sideEpoch=q->sideEpoch;
        try{
            if(!db||q->reload){db.reset();db=std::make_unique<Catalog>(home);}
            auto& reader=routes[q->pid];
            reader.ForgetClosed([&](HWND h){DWORD id=0;GetWindowThreadProcessId(h,&id);return id==q->pid;});
            auto locate=[&]{
                u->route=reader.Read(q->pid,q->host,[&]{
                    const HWND fg=GetForegroundWindow();
                    DWORD activePid=0;
                    GetWindowThreadProcessId(fg,&activePid);
                    return activePid!=q->pid||GetAncestor(fg,GA_ROOTOWNER)==q->host;
                });
                u->settings=reader.InSettings(q->host);u->draft=reader.InDraft(q->host);
                u->pool=u->route?reader.Pool(q->host):local;
            };
            locate();
            auto sideRoute=[&]() -> std::wstring {
                if(!q->sideEpoch||u->settings||u->draft||!u->route||u->route->empty())return {};
                return ActiveSideRoute(home,*u->route);
            };
            const int64_t now=ui::nowMs();
            const auto tick=GetTickCount64();
            const bool nav=u->route!=q->route||u->draft!=q->draft;
            const bool full=tick>=nextFull||q->reload||nav||!q->current;
            bool refresh=q->force||q->reload||nav||!q->current||minute!=now/60000;
            std::wstring scannedSide;
            if(full){
                nextFull=tick+1500;
                scannedSide=sideRoute();
                refresh=db->Refresh(u->route.value_or(L""),scannedSide)||refresh;
                locate();
                refresh=refresh||u->route!=q->route||u->draft!=q->draft;
            }else if(!u->settings&&u->route&&q->current){
                refresh=db->RefreshRoute(*q->current,*u->route)||refresh;
            }
            if(refresh){
                minute=now/60000;
                if(u->pool){
                    auto visited=u->pool->Visited();
                    auto chosen=u->pool->Selection(u->route);
                    u->view=std::make_shared<View>(db->Read(chosen,now,u->route,u->route?&visited:nullptr));
                }else{u->view=std::make_shared<View>();u->view->Desktop=true;}
                if(!u->settings&&!nav&&!u->view->Manual)u->view->Picker=q->picker;
            }
            // A scan or dashboard rebuild can span a tab switch. Resolve
            // the selection last, independently of any pinned main view.
            const auto selected=sideRoute();
            if(!selected.empty()){
                u->side=selected==scannedSide ? db->ReadSide(*u->route,selected)
                                             : db->RefreshSide(*u->route,selected);
            }
        }catch(...){u->failed=true;}
        {
            std::lock_guard hold(lock);
            if(stopping)return;
            ready=std::move(u);
        }
        PostMessageW(target,message,0,0);
    }
}
}
