#pragma once
#include "desktop.hpp"
#include "metrics.hpp"
#include <thread>
#include <condition_variable>
#include <memory>
namespace pulse {
struct Request {
    HWND host=nullptr;
    DWORD pid=0;
    uint64_t revision=0;
    bool force=false,reload=false,draft=false;
    std::optional<std::wstring> route;
    std::shared_ptr<const View> current;
    ModelChoice picker;
    uint64_t sideEpoch=0;
};
struct Update {
    HWND host=nullptr;
    DWORD pid=0;
    uint64_t revision=0;
    bool settings=false,draft=false,failed=false;
    std::optional<std::wstring> route;
    std::shared_ptr<ConversationPool> pool;
    std::shared_ptr<View> view;
    uint64_t sideEpoch=0;
    std::optional<SideUsage> side;
};
// One serial owner of log offsets. An update is never queued behind another
// update. UI and file reader share read-only snapshots until the next result.
class Feed {
    std::wstring home;
    HWND target;
    UINT message;
    std::mutex lock;
    std::condition_variable changed;
    bool stopping=false,busy=false;
    std::unique_ptr<Request> queued;
    std::unique_ptr<Update> ready;
    std::thread worker;
    void run();
public:
    Feed(const std::wstring& home,HWND target,UINT message);
    ~Feed();
    bool request(Request req);
    std::unique_ptr<Update> take();
};
}
