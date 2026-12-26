#include "tracker.hpp"
#include "effort.hpp"

#include <ole2.h>
#include <UIAutomation.h>
#include <wrl/client.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <string_view>
#include <utility>
#include <vector>

namespace pulse {
namespace {

using Microsoft::WRL::ComPtr;
using Element = ComPtr<IUIAutomationElement>;
using namespace std::chrono;

int64_t Tick() {
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

int64_t UnixMs() {
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

bool Nonempty(const RECT& r) {
    return r.right > r.left && r.bottom > r.top;
}

bool Overlaps(const RECT& a, const RECT& b) {
    return a.left < b.right && a.right > b.left && a.top < b.bottom && a.bottom > b.top;
}

struct Target {
    HWND window;
    DWORD pid;
    double dpi;
    bool native;
};

// An Electron dropdown can be in the document or a separate owned HWND.
// A second top-level chat in the same process is never part of that menu.
bool InTarget(HWND hwnd,const Target& target) {
    auto root=GetAncestor(hwnd,GA_ROOT);
    if(root==target.window)return true;
    DWORD pid=0;
    return root&&GetWindowThreadProcessId(root,&pid)&&pid==target.pid&&
        GetAncestor(root,GA_ROOTOWNER)==target.window;
}

struct Fix {
    Dock geometry;
    ComposerLayout layout;
    PickerHistory::Reading sample;
    int64_t at;
    std::optional<PickerHistory::Reading> manual;
};

// UIA nodes may vanish midway through a scan when Electron rebuilds a pane.
// A failed scan must never be treated as a confirmed transition to settings.
struct Unavailable {};
void Check(HRESULT hr) {
    if (FAILED(hr)) throw Unavailable{};
}

struct String {
    BSTR value = nullptr;
    ~String() { SysFreeString(value); }
    String() = default;
    String(const String&) = delete;
    String& operator=(const String&) = delete;
    std::wstring_view view() const {
        return value ? std::wstring_view(value, SysStringLen(value)) : std::wstring_view{};
    }
    bool contains(std::wstring_view key) const {
        return view().find(key) != std::wstring_view::npos;
    }
};

RECT Bounds(const Element& item) {
    RECT r{};
    Check(item->get_CurrentBoundingRectangle(&r));
    return r;
}

// Only this worker holds COM interfaces. Discovery caches class names and
// geometry. Look for an effort option only while interacting with the picker.
class Selector {
    ComPtr<IUIAutomation> automation_;
    ComPtr<IUIAutomationTreeWalker> walker_;
    ComPtr<IUIAutomationCondition> controls_;
    ComPtr<IUIAutomationCacheRequest> request_;
    Element button_, body_, access_, editor_;
    RECT prior_{}, lastFrame_{};
    SelectorMotion motion_;
    int64_t checkRow_ = 0;
    EffortGesture gesture_;
    bool down_=false, expanded_=false;
    int64_t nextFocus_=0, nextHover_=0, hotAt_=0, nextAria_=0, rebindAt_=0;
    RECT hotBounds_{}, picker_{}, nearby_{};
    std::wstring hotOption_;

    // Inspect only selection controls in the foreground Codex popup. Never
    // read the editor, arbitrary text under the pointer, or another process.
    std::wstring strengthItem(Element item,const Target& target,POINT* click,RECT* bounds=nullptr){
        for(int level=0;item&&level<5;++level){
            CONTROLTYPEID kind{};int pid=0;
            if(FAILED(item->get_CurrentControlType(&kind))||FAILED(item->get_CurrentProcessId(&pid))||
               DWORD(pid)!=target.pid||kind==UIA_EditControlTypeId||kind==UIA_DocumentControlTypeId)return {};
            if(kind==UIA_MenuItemControlTypeId||kind==UIA_ListItemControlTypeId||
               kind==UIA_RadioButtonControlTypeId||kind==UIA_ButtonControlTypeId||
               kind==UIA_CheckBoxControlTypeId||kind==UIA_DataItemControlTypeId){
                RECT r{};BOOL off=TRUE;
                if(FAILED(item->get_CurrentBoundingRectangle(&r))||!Nonempty(r)||!Overlaps(r,nearby_)||
                   (click&&!PtInRect(&r,*click))||FAILED(item->get_CurrentIsOffscreen(&off))||off)return {};
                if(!click){
                    BOOL focused=FALSE;
                    POINT center{(r.left+r.right)/2,(r.top+r.bottom)/2};
                    if(FAILED(item->get_CurrentHasKeyboardFocus(&focused))||!focused||
                       !InTarget(WindowFromPoint(center),target))return {};
                }
                String name;
                if(SUCCEEDED(item->get_CurrentName(&name.value))){
                    if(bounds)*bounds=r;
                    return EffortGesture::label(name.view());
                }
                return {};
            }
            Element parent;
            if(FAILED(walker_->GetParentElement(item.Get(),&parent)))break;
            item=std::move(parent);
        }
        return {};
    }
    bool observe(const Target& target,const Fix* previous){
        const auto now=UnixMs();
        bool watching=gesture_.watching(now);
        const bool fresh=previous&&Tick()-previous->at<600;
        if(!automation_||(!fresh&&!watching)||!InTarget(GetForegroundWindow(),target)){
            resetIntent();return false;
        }
        if(fresh)picker_=previous->layout.picker;
        if(watching&&!gesture_.selected&&(GetAsyncKeyState(VK_ESCAPE)&0x8000)){
            resetIntent();return false;
        }
        POINT pt{};
        if(!GetCursorPos(&pt))return false;
        bool inButton=fresh&&PtInRect(&picker_,pt)!=FALSE;
        if(button_&&now>=nextAria_&&!gesture_.selected){
            nextAria_=now+(watching?95:180);
            String aria;
            if(SUCCEEDED(button_->get_CurrentAriaProperties(&aria.value))){
                if(aria.contains(L"expanded=true")){
                    if(!watching&&fresh){
                        hotOption_.clear();gesture_.open(previous->sample.Choice,now);watching=gesture_.watching(now);
                    }
                    expanded_=true;
                }else if(expanded_&&aria.contains(L"expanded=false")&&
                         !(GetAsyncKeyState(GetSystemMetrics(SM_SWAPBUTTON)?VK_RBUTTON:VK_LBUTTON)&0x8000)){
                    resetIntent();return false;
                }
            }
        }
        if(!watching&&!inButton){down_=false;return false;}
        HWND h=WindowFromPoint(pt);
        const bool ours=InTarget(h,target);
        const bool down=ours&&(GetAsyncKeyState(GetSystemMetrics(SM_SWAPBUTTON)?VK_RBUTTON:VK_LBUTTON)&0x8000)!=0;
        const bool press=down&&!down_;down_=down;
        nearby_=picker_;
        InflateRect(&nearby_,int(650*target.dpi),int(640*target.dpi));
        const bool inMenu=ours&&!inButton&&PtInRect(&nearby_,pt);
        if(press&&inButton){
            hotOption_.clear();gesture_.open(previous->sample.Choice,now);
        }else if(watching&&!gesture_.selected){
            if(press&&!inMenu){resetIntent();return false;}
            // Some menus disappear on button-down. Cache only a recognized
            // option, and require the actual press inside its recent bounds.
            if(inMenu&&(press||(!down&&now>=nextHover_))){
                nextHover_=now+65;
                Element hit;RECT bounds{};std::wstring strength;
                if(SUCCEEDED(automation_->ElementFromPoint(pt,&hit)))
                    strength=strengthItem(std::move(hit),target,&pt,&bounds);
                if(press){
                    if(strength.empty()&&now-hotAt_<=175&&PtInRect(&hotBounds_,pt))strength=hotOption_;
                    if(!strength.empty())gesture_.pick(strength,now);
                    hotOption_.clear();
                }else{
                    hotOption_=std::move(strength);hotBounds_=bounds;hotAt_=now;
                }
            }
            if(!down&&now>=nextFocus_){
                nextFocus_=now+45;
                Element item;
                if(SUCCEEDED(automation_->GetFocusedElement(&item))){
                    auto effort=strengthItem(std::move(item),target,nullptr);
                    if(!effort.empty()&&((GetAsyncKeyState(VK_RETURN)|GetAsyncKeyState(VK_SPACE))&0x8000))
                        gesture_.pick(effort,now);
                }
            }
        }
        return inButton||gesture_.watching(now);
    }

    void Initialize() {
        ComPtr<IUIAutomation> automation;
        if (FAILED(CoCreateInstance(__uuidof(CUIAutomation8), nullptr, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(&automation)))) {
            Check(CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER,
                                   IID_PPV_ARGS(&automation)));
        }
        ComPtr<IUIAutomation2> v2;
        if (SUCCEEDED(automation.As(&v2))) {
            v2->put_ConnectionTimeout(1200);
            v2->put_TransactionTimeout(1800);
        }
        Check(automation->get_RawViewWalker(&walker_));
        ComPtr<IUIAutomationCondition> button, edit;
        VARIANT kind{};
        kind.vt = VT_I4;
        kind.lVal = UIA_ButtonControlTypeId;
        Check(automation->CreatePropertyCondition(UIA_ControlTypePropertyId, kind, &button));
        kind.lVal = UIA_EditControlTypeId;
        Check(automation->CreatePropertyCondition(UIA_ControlTypePropertyId, kind, &edit));
        Check(automation->CreateOrCondition(button.Get(), edit.Get(), &controls_));
        Check(automation->CreateCacheRequest(&request_));
        for (auto property : {UIA_ControlTypePropertyId, UIA_ClassNamePropertyId,
                              UIA_BoundingRectanglePropertyId, UIA_IsOffscreenPropertyId})
            Check(request_->AddProperty(property));
        automation_ = std::move(automation);
    }

    Element ComposerParent(const Element& item) {
        Element parent;
        Check(walker_->GetParentElement(item.Get(), &parent));
        if (parent) {
            String style;
            Check(parent->get_CurrentClassName(&style.value));
            if (!style.contains(L"ComposerLayoutBody")) parent.Reset();
        }
        return parent;
    }

public:
    void resetIntent(){
        gesture_={};down_=expanded_=false;nextFocus_=nextHover_=hotAt_=nextAria_=rebindAt_=0;
        hotOption_.clear();
    }
    bool PollInput(const Target& target,const Fix* prior){
        // Poll before rebinding. A modal popup may hide the composer from
        // the accessibility tree for the entire duration of the gesture.
        if(!gesture_.watching(UnixMs())&&gesture_.opened)resetIntent();
        return observe(target,prior);
    }
    bool HoldRebind() {
        return !button_&&gesture_.watching(UnixMs())&&Tick()<rebindAt_;
    }
    void Forget() {
        rebindAt_=Tick()+125;
        button_.Reset();
        body_.Reset();
        access_.Reset();
        editor_.Reset();
        prior_ = {};
        checkRow_ = 0;
        motion_.Reset();
    }

    bool Bind(const Target& target, bool& composer, int& visible, ComposerLayout& unbound) {
        if (button_) return true;
        if (!automation_) Initialize();
        Element root;
        Check(automation_->ElementFromHandle(target.window, &root));
        if (!root) throw Unavailable{};
        int pid = 0;
        Check(root->get_CurrentProcessId(&pid));
        if (static_cast<DWORD>(pid) != target.pid) throw Unavailable{};
        const RECT frame = Bounds(root);
        if (!Nonempty(frame)) throw Unavailable{};
        ComPtr<IUIAutomationElementArray> all;
        Check(root->FindAllBuildCache(TreeScope_Descendants, controls_.Get(), request_.Get(), &all));
        if (!all) throw Unavailable{};
        int count = 0;
        Check(all->get_Length(&count));
        RECT model{};
        std::vector<std::pair<RECT, Element>> neighbors;
        std::vector<std::pair<Element, Element>> editors;
        for (int i = 0; i < count; ++i) {
            Element item;
            Check(all->GetElement(i, &item));
            if (!item) throw Unavailable{};
            BOOL offscreen = FALSE;
            Check(item->get_CachedIsOffscreen(&offscreen));
            if (offscreen) continue;
            RECT r{};
            Check(item->get_CachedBoundingRectangle(&r));
            if (!Nonempty(r) || !Overlaps(r, frame)) continue;
            CONTROLTYPEID type{};
            String style;
            Check(item->get_CachedControlType(&type));
            Check(item->get_CachedClassName(&style.value));
            if (type == UIA_EditControlTypeId) {
                if (style.contains(L"ProseMirror")) {
                    if (auto parent = ComposerParent(item)) {
                        composer = true;
                        editors.emplace_back(item, std::move(parent));
                    }
                }
                continue;
            }
            ++visible;
            if (style.contains(L"token-button-composer")) composer = true;
            if (!style.contains(L"h-token-button-composer")) continue;
            neighbors.emplace_back(r, item);
            if (!style.contains(L"/composer-control:") || (button_ && r.bottom <= model.bottom))
                continue;
            auto parent = ComposerParent(item);
            if (!parent) continue;
            model = r;
            body_ = std::move(parent);
            button_ = std::move(item);
        }
        for (const auto& [edit, parent] : editors) {
            if (!button_) {
                const RECT body = Bounds(parent);
                if (!Nonempty(unbound.body) || body.bottom > unbound.body.bottom)
                    unbound = {body, Bounds(edit), {}};
                continue;
            }
            BOOL same = FALSE;
            Check(automation_->CompareElements(parent.Get(), body_.Get(), &same));
            if (same) { editor_ = edit; break; }
        }
        if (!button_) return false;

        // Opening a sidebar can narrow the permissions control.
        const RECT row = Bounds(body_);
        LONG end = row.left;
        for (const auto& [r, neighbor] : neighbors) {
            if (r.left >= row.left && r.right <= model.left + 1 && r.right > end &&
                std::abs(r.top - model.top) <= 3 * target.dpi) {
                access_ = neighbor;
                end = r.right;
            }
        }
        return true;
    }

    // Reading the row and model label costs separate provider calls. When
    // stationary, reuse the committed geometry between 150 ms row samples.
    int Scan(const Target& target, const Fix* previous, bool active, bool fast, bool interacting,
             std::shared_ptr<const Fix>& result, bool& notify) {
        const RECT model = Bounds(button_);
        const auto now = Tick();
        BOOL offscreen = FALSE;
        if (now >= checkRow_) Check(button_->get_CurrentIsOffscreen(&offscreen));
        if (!Nonempty(model) || offscreen) {
            Forget();
            return 25;
        }
        const bool moved = !previous || !EqualRect(&model, &prior_);
        if (!moved) {
            motion_.Reset();
            if (now < checkRow_) return interacting?10:ModelTracker::PollDelay(active, fast);
        }

        const RECT row = Bounds(body_);
        // The same button can survive a switch to the single-line prompt.
        // Recheck the editor on each row sample without fetching its text.
        const ComposerLayout layout{row, editor_ ? Bounds(editor_) : RECT{}, model};
        RECT access{};
        if (access_ && FAILED(access_->get_CurrentBoundingRectangle(&access))) access_.Reset();
        auto geometry = ModelTracker::Measure(model, row, access_ ? &access : nullptr,
                                              target.dpi, target.native);
        if (!geometry) {
            Forget();
            return 25;
        }
        if (moved) {
            const RECT again = Bounds(button_);
            if (!EqualRect(&again, &model)) {
                motion_.Reset();
                return ModelTracker::PollDelay(active, true);
            }
        }
        RECT frame{};
        if (!GetWindowRect(target.window, &frame) || !Overlaps(frame, model))
            throw Unavailable{};
        if (layout.Place(*geometry, target.dpi) &&
            !motion_.Accept(previous ? &previous->geometry : nullptr, *geometry,
                            !EqualRect(&frame, &lastFrame_), target.dpi, now))
            return SelectorMotion::ConfirmMs;

        String label;
        ModelChoice choice;
        if (SUCCEEDED(button_->get_CurrentName(&label.value)))
            choice = ModelChoice::ParsePicker(label.view());
        // Discard a read that stalled long enough to age out before delivery.
        if (Tick() - now >= 450) throw Unavailable{};
        prior_ = model;
        lastFrame_ = frame;
        checkRow_ = now + 150;
        notify = moved || previous->geometry.Left != geometry->Left ||
                 previous->geometry.ComposerRight != geometry->ComposerRight ||
                 !EqualRect(&layout.editor, &previous->layout.editor) ||
                 !EqualRect(&layout.body, &previous->layout.body) ||
                 now - previous->at >= 450 || !choice.Same(previous->sample.Choice);
        const auto wall=UnixMs();
        auto manual=gesture_.match(choice,wall);
        if(!manual&&previous&&previous->manual&&
           (choice.Model.empty()||choice.Same(previous->manual->Choice)||
            partialEffort(choice,previous->manual->Choice)))manual=previous->manual;
        result = std::make_shared<Fix>(Fix{*geometry, layout, {wall, std::move(choice)}, now, std::move(manual)});
        return interacting?10:ModelTracker::PollDelay(active, fast || notify);
    }
};

} // namespace

bool ComposerLayout::CanProbe(double dpi) const {
    // Pixel fallback is only meaningful below a verified editor. In a
    // one-line prompt the '+' and send glyphs flank the editable text.
    return dpi > 0 && !Nonempty(picker) && Nonempty(editor) && Overlaps(editor, body) &&
           body.bottom - editor.bottom >= 32 * dpi;
}

std::optional<InlineSlot> ComposerLayout::Place(const Dock& dock, double dpi) const {
    if (!Nonempty(body) || !(dpi > 0)) return {};
    const bool bound = Nonempty(picker);
    if (!bound && !CanProbe(dpi)) return {};
    if (bound && (!Overlaps(picker, body) || dock.ModelMid < picker.top || dock.ModelMid >= picker.bottom))
        return {};
    // Even if accessibility temporarily omits the editor, never use a
    // body with only enough height for the picker and its own padding.
    if (bound && !Nonempty(editor) && picker.top - body.top < picker.bottom - picker.top) return {};
    const int gap = dock.Available(dpi);
    if (gap < 34) return {};
    const int pitch = std::min(26, (gap - 2) / 4);
    const int raw = int(std::ceil((pitch * 4 + 2) * dpi));
    const int trim = int(std::nearbyint(std::max(0., (raw - (3 * pitch + 20) * dpi) / 2)));
    const int half = int(std::nearbyint(16 * dpi));
    const int w = raw - 2 * trim;
    int x = dock.StripX(raw, pitch, dpi) + trim;
    if (bound) x = std::min(x, int(picker.left) - w);
    const RECT strip{x, dock.ModelMid - half, x + w, dock.ModelMid + half};
    if (strip.left < body.left || strip.top < body.top || strip.bottom > body.bottom ||
        strip.right > body.right || strip.left < dock.Left || strip.right > dock.Picker) return {};
    if (Nonempty(editor) && (!Overlaps(editor, body) || strip.top < editor.bottom)) return {};
    return InlineSlot{strip, pitch};
}

bool ComposerPresence::Observe(bool present, int visibleButtons, int64_t now) {
    const bool old = Visible;
    if (present) {
        missingSince_ = -1;
        Visible = true;
    } else if (visibleButtons < 3) {
        missingSince_ = -1;
    } else if (missingSince_ < 0) {
        missingSince_ = now;
    } else if (now - missingSince_ >= 120) {
        Visible = false;
    }
    return Visible != old;
}

std::optional<Dock> ModelTracker::Measure(const RECT& model, const RECT& row, const RECT* access,
                                           double dpi, bool native) {
    const double h = double(model.bottom) - model.top;
    const double w = double(model.right) - model.left;
    if (!(dpi > 0) || !Nonempty(model) || !Nonempty(row) || !Overlaps(model, row) ||
        h < 12 * dpi || h > 54 * dpi || w < 10 * dpi || row.right - row.left < 110 * dpi)
        return std::nullopt;
    double scale = h / 28;
    if (std::abs(scale - dpi) < 0.06 * dpi) scale = dpi;
    const auto round = [](double n) { return static_cast<int>(std::nearbyint(n)); };
    Dock place;
    place.Scale = scale;
    place.NativeRing = native;
    place.Picker = round(model.left + std::min(9.6 * scale, w * .36));
    place.Center = round(model.top + h * .5);
    place.ModelMid = place.Center + round(.8 * scale);
    place.LastIcon = Dock::LastCenter(place.Picker, scale, native);
    place.Right = place.LastIcon + round(14 * dpi);
    place.ComposerRight = row.right;
    place.Left = round(row.left + 114 * scale);
    if (access && Nonempty(*access) && access->right <= model.left + 1 && access->left >= row.left &&
        std::abs(access->top - model.top) < 3 * scale)
        place.Left = access->right;
    return place;
}

struct ModelTracker::State {
    std::mutex mutex;
    std::condition_variable event;
    bool changed = false, stopped = false, active = false;
    int64_t boostUntil = 0;
    HWND notifyWindow;
    UINT notifyMessage;
    std::shared_ptr<const Target> target;
    std::shared_ptr<const Fix> latest;
    ComposerPresence composer;
    ComposerLayout unbound;
    int64_t unboundAt = 0;

    State(HWND window, UINT message) : notifyWindow(window), notifyMessage(message) {}

    void Signal() {
        changed = true;
        event.notify_one();
    }

    void Notify() const {
        if (notifyWindow && notifyMessage) PostMessageW(notifyWindow, notifyMessage, 0, 0);
    }

    void Watch() {
        Selector selector;
        std::shared_ptr<const Target> bound;
        int64_t fastUntil = 0;
        int delay = -1;
        for (;;) {
            // No provider calls while the UI thread could be waiting for the lock.
            std::unique_lock lock(mutex);
            auto ready = [&] { return changed || stopped; };
            if (delay < 0) event.wait(lock, ready);
            else event.wait_for(lock, milliseconds(delay), ready);
            if (stopped) return;
            changed = false;
            auto item = target;
            auto prior = latest;
            const bool foreground = active;
            const bool fast = Tick() < std::max(fastUntil, boostUntil);
            lock.unlock();

            if (bound != item) {
                bound = item;
                selector.Forget();
                selector.resetIntent();
            }
            if (!item) {
                delay = -1;
                continue;
            }
            try {
                DWORD pid = 0;
                if (!GetWindowThreadProcessId(item->window, &pid) || pid != item->pid)
                    throw Unavailable{};
                const bool interacting=selector.PollInput(*item,prior.get());
                if(interacting&&selector.HoldRebind()){delay=12;continue;}
                bool present = false;
                int visible = 0;
                ComposerLayout observed;
                if (!selector.Bind(*item, present, visible, observed)) {
                    selector.Forget();
                    lock.lock();
                    if (item != target || stopped) continue;
                    const auto now = Tick();
                    bool notify = composer.Observe(present, visible, now);
                    if (present || !composer.Visible) {
                        notify = notify || latest || !EqualRect(&unbound.body, &observed.body) ||
                                 !EqualRect(&unbound.editor, &observed.editor);
                        latest.reset();
                        unbound = observed;
                        unboundAt = now;
                    }
                    if (notify) Notify();
                    delay = interacting ? 12 : composer.Visible ? 125 : 320;
                    continue;
                }
                std::shared_ptr<const Fix> result;
                bool notify = false;
                delay = selector.Scan(*item, prior.get(), foreground, fast, interacting, result, notify);
                if (!result) continue;
                lock.lock();
                if (item != target || stopped) continue;
                latest = std::move(result);
                unbound = {};
                if (composer.Observe(true, 0, latest->at) || notify) {
                    fastUntil = latest->at + 360;
                    Notify();
                }
            } catch (const Unavailable&) {
                selector.Forget();
                delay = 60;
            }
        }
    }
};

ModelTracker::ModelTracker(HWND window, UINT message)
    : state_(std::make_shared<State>(window, message)),
      worker_([state = state_] {
          if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return;
          state->Watch();
          CoUninitialize();
      }) {}

ModelTracker::~ModelTracker() { Dispose(); }

void ModelTracker::Dispose() {
    auto& s = *state_;
    {
        std::lock_guard lock(s.mutex);
        if (s.stopped) return;
        s.stopped = true;
        s.notifyWindow = nullptr;
        s.latest.reset();
        s.target.reset();
        s.Signal();
    }
    // A suspended UIA provider must not hold the UI thread open on exit.
    // The worker keeps its own shared state and owns no UI object pointers.
    if (WaitForSingleObject(worker_.native_handle(), 120) == WAIT_OBJECT_0) worker_.join();
    else worker_.detach();
}

void ModelTracker::Wake() {
    auto& s = *state_;
    std::lock_guard lock(s.mutex);
    if (s.stopped) return;
    s.boostUntil = Tick() + 460;
    s.Signal();
}

std::shared_ptr<const Dock> ModelTracker::Follow(HWND window, DWORD pid, double dpi,
                                                  bool native, bool active, ComposerLayout* layout) {
    if (layout) *layout = {};
    auto& s = *state_;
    std::lock_guard lock(s.mutex);
    if (s.stopped) return {};
    const bool resume = active && !s.active;
    s.active = active;
    if (!window) {
        if (s.target) {
            s.target.reset();
            s.latest.reset();
            s.Signal();
        }
        return {};
    }
    if (!s.target || s.target->window != window || s.target->pid != pid ||
        s.target->dpi != dpi || s.target->native != native) {
        s.target = std::make_shared<Target>(Target{window, pid, dpi, native});
        s.latest.reset();
        s.composer = {};
        s.unbound = {};
        s.Signal();
        return {};
    }
    if (resume) {
        s.boostUntil = Tick() + 460;
        s.Signal();
    }
    if (!s.composer.Visible) return {};
    const auto now = Tick();
    if (!s.latest) {
        if (layout && now - s.unboundAt < 450) *layout = s.unbound;
        return {};
    }
    if (now - s.latest->at >= 450) return {};
    if (layout) *layout = s.latest->layout;
    return std::shared_ptr<const Dock>(s.latest, &s.latest->geometry);
}

bool ModelTracker::HasComposer() const {
    auto& s = *state_;
    std::lock_guard lock(s.mutex);
    return s.target && s.composer.Visible;
}

std::optional<RECT> ModelTracker::PickerBounds(HWND window) const {
    auto& s = *state_;
    std::lock_guard lock(s.mutex);
    if (!s.target || s.target->window != window || !s.composer.Visible || !s.latest ||
        Tick() - s.latest->at >= 450)
        return std::nullopt;
    return s.latest->layout.picker;
}

std::optional<PickerHistory::Reading> ModelTracker::Selection(HWND window,
    std::optional<PickerHistory::Reading>* manual) const {
    auto& s = *state_;
    std::lock_guard lock(s.mutex);
    if(manual)manual->reset();
    if (!s.target || s.target->window != window || !s.latest || Tick() - s.latest->at >= 600)
        return std::nullopt;
    if(manual)*manual=s.latest->manual;
    return s.latest->sample;
}

} // namespace pulse
