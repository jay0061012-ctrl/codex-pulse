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
    SideSlot side;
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
    ComPtr<IUIAutomationCondition> controls_, edits_;
    ComPtr<IUIAutomationCacheRequest> request_, ancestry_;
    struct Controls {
        Element body, editor, button, access;
        RECT row{}, model{};
    };
    Controls main_, side_;
    RECT prior_{}, lastFrame_{};
    SelectorMotion motion_;
    ComposerRefresh refresh_;
    int64_t checkRow_ = 0, rediscover_ = 0, checkEditors_ = 0, checkColumns_ = 0;
    bool foreground_ = false;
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
        const bool fresh=previous&&Nonempty(previous->layout.picker)&&Tick()-previous->at<600;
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
        if(main_.button&&now>=nextAria_&&!gesture_.selected){
            nextAria_=now+(watching?95:180);
            String aria;
            if(SUCCEEDED(main_.button->get_CurrentAriaProperties(&aria.value))){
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
        edits_ = std::move(edit);
        Check(automation->CreateCacheRequest(&ancestry_));
        Check(ancestry_->AddProperty(UIA_ClassNamePropertyId));
        Check(automation->CreateCacheRequest(&request_));
        for (auto property : {UIA_ControlTypePropertyId, UIA_ClassNamePropertyId,
                              UIA_BoundingRectanglePropertyId, UIA_IsOffscreenPropertyId})
            Check(request_->AddProperty(property));
        automation_ = std::move(automation);
    }

    Element ComposerParent(const Element& item) {
        Element parent;
        Check(walker_->GetParentElementBuildCache(item.Get(), ancestry_.Get(), &parent));
        if (parent) {
            String style;
            Check(parent->get_CachedClassName(&style.value));
            if (!style.contains(L"ComposerLayoutBody")) parent.Reset();
        }
        return parent;
    }

    bool InTab(Element node) {
        for (int depth = 0; node && depth < 16; ++depth) {
            Element parent;
            Check(walker_->GetParentElementBuildCache(node.Get(), ancestry_.Get(), &parent));
            node = std::move(parent);
            if (!node) break;
            String style;
            Check(node->get_CachedClassName(&style.value));
            if (style.contains(L"thread-tab-controls")) return true;
            if (style.contains(L"@container/app-shell-main-content")) break;
        }
        return false;
    }

    // An incomplete toolbar should not repeatedly force an expensive tree
    // walk while the other column is in use. ComposerParent requires both
    // the editor and picker to be direct children of this exact body.
    bool StillMissingPicker(const Controls& row) {
        if (!row.body || !row.editor || row.button) return false;
        ComPtr<IUIAutomationElementArray> children;
        Check(row.body->FindAllBuildCache(TreeScope_Children, controls_.Get(), request_.Get(), &children));
        if (!children) return false;
        int n = 0;
        Check(children->get_Length(&n));
        bool sawEditor = false;
        for (int i = 0; i < n; ++i) {
            Element child;
            Check(children->GetElement(i, &child));
            if (!child) return false;
            BOOL offscreen = FALSE;
            Check(child->get_CachedIsOffscreen(&offscreen));
            if (offscreen) continue;
            String style;
            Check(child->get_CachedClassName(&style.value));
            if (style.contains(L"/composer-control:")) return false;
            if (style.contains(L"ProseMirror")) {
                BOOL same = FALSE;
                Check(automation_->CompareElements(row.editor.Get(), child.Get(), &same));
                if (!same || sawEditor) return false;
                sawEditor = true;
            }
        }
        return sawEditor;
    }

    // A fixed-width main composer can stay perfectly still while a side
    // chat opens. Look for a second editor without enumerating every button
    // or reading a single character from either input.
    bool AddedEditor(const Element& root) {
        ComPtr<IUIAutomationElementArray> edits;
        Check(root->FindAllBuildCache(TreeScope_Descendants, edits_.Get(), request_.Get(), &edits));
        if (!edits) throw Unavailable{};
        int n = 0;
        Check(edits->get_Length(&n));
        for (int i = 0; i < n; ++i) {
            Element item;
            Check(edits->GetElement(i, &item));
            if (!item) throw Unavailable{};
            RECT r{};
            BOOL off = FALSE;
            Check(item->get_CachedBoundingRectangle(&r));
            if (!Nonempty(r) || r.left < main_.row.right || !Overlaps(r, lastFrame_)) continue;
            Check(item->get_CachedIsOffscreen(&off));
            if (off) continue;
            String style;
            Check(item->get_CachedClassName(&style.value));
            if (style.contains(L"ProseMirror") && ComposerParent(item)) return true;
        }
        return false;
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
        return !main_.button&&gesture_.watching(UnixMs())&&Tick()<rebindAt_;
    }
    void Forget() {
        rebindAt_=Tick()+125;
        main_ = {};
        side_ = {};
        prior_ = {};
        refresh_ = {};
        checkRow_ = 0;
        motion_.Reset();
    }

    bool Bind(const Target& target, bool& composer, int& visible, ComposerLayout& unbound, bool active) {
        const auto now = Tick();
        const int probeDelay = active ? 400 : 1000;
        const bool resumed = active && !foreground_;
        foreground_ = active;
        bool probe = false;
        if (main_.button || side_.button) {
            if (gesture_.watching(UnixMs())) return true;
            if (now < rediscover_ && !resumed) {
                if (side_.body || now < checkEditors_ ||
                    lastFrame_.right - main_.row.right < 150 * target.dpi) return true;
                probe = true;
            } else if (!resumed && now < checkColumns_ && main_.body && side_.body &&
                       ((main_.button && main_.editor && StillMissingPicker(side_)) ||
                        (side_.button && side_.editor && side_.access && StillMissingPicker(main_)))) {
                // Scan still reads current geometry and invalidates obsolete
                // controls. Periodically recheck both column identities.
                rediscover_ = std::min<int64_t>(checkColumns_, Tick() + probeDelay);
                return true;
            }
        }
        if (!automation_) Initialize();
        Element root;
        Check(automation_->ElementFromHandle(target.window, &root));
        if (!root) throw Unavailable{};
        int pid = 0;
        Check(root->get_CurrentProcessId(&pid));
        if (static_cast<DWORD>(pid) != target.pid) throw Unavailable{};
        checkEditors_ = now + probeDelay;
        if (probe && !AddedEditor(root)) return true;
        const RECT frame = Bounds(root);
        if (!Nonempty(frame)) throw Unavailable{};
        ComPtr<IUIAutomationElementArray> all;
        Check(root->FindAllBuildCache(TreeScope_Descendants, controls_.Get(), request_.Get(), &all));
        if (!all) throw Unavailable{};
        int count = 0;
        Check(all->get_Length(&count));
        std::vector<std::pair<RECT, Element>> neighbors;
        std::vector<Controls> rows;
        auto group = [&](const Element& parent) -> Controls& {
            for (auto& controls : rows) {
                BOOL same = FALSE;
                Check(automation_->CompareElements(parent.Get(), controls.body.Get(), &same));
                if (same) return controls;
            }
            auto& next = rows.emplace_back();
            next.body = parent;
            next.row = Bounds(parent);
            return next;
        };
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
                        group(parent).editor = item;
                    }
                }
                continue;
            }
            ++visible;
            if (style.contains(L"token-button-composer")) composer = true;
            if (!style.contains(L"h-token-button-composer")) continue;
            neighbors.emplace_back(r, item);
            if (!style.contains(L"/composer-control:")) continue;
            auto parent = ComposerParent(item);
            if (!parent) continue;
            auto& controls = group(parent);
            if (!controls.button || r.bottom > controls.model.bottom) {
                controls.model = r;
                controls.button = item;
            }
        }
        std::vector<RECT> bodies;
        std::vector<bool> tabs;
        for (auto& controls : rows) {
            const auto& row = controls.row;
            const auto& model = controls.model;
            bodies.push_back(row);
            tabs.push_back(InTab(controls.body));
            if (!controls.button) continue;
            LONG end = row.left;
            for (const auto& [r, neighbor] : neighbors) {
                if (r.left >= row.left && r.right <= model.left + 1 && r.right > end &&
                    std::abs(r.top - model.top) <= 3 * target.dpi) {
                    controls.access = neighbor;
                    end = r.right;
                }
            }
        }
        auto [left, right] = ComposerColumns(bodies, tabs);
        if (left < 0) return false;
        main_ = std::move(rows[left]);
        side_ = right >= 0 ? std::move(rows[right]) : Controls{};
        const bool incomplete = side_.body && (!main_.button || !main_.editor ||
            !side_.button || !side_.editor || !side_.access);
        auto delay = refresh_.Delay(active, incomplete);
        // A picker missing from a full-size row is often a transient rebuild.
        // Genuine one-line prompts can remain compact and use normal backoff.
        const auto fullSize = [&](const Controls& row) {
            return row.body && row.row.bottom-row.row.top >= 64*target.dpi;
        };
        if ((!main_.button && fullSize(main_)) ||
            ((!side_.button || !side_.editor || !side_.access) && fullSize(side_)))
            delay = std::min(delay, probeDelay);
        rediscover_ = Tick() + delay;
        checkColumns_ = Tick() + (active ? 6500 : 10000);
        checkRow_ = 0;
        if (!main_.button && !side_.button) {
            if (main_.editor && !side_.body) unbound = {main_.row, Bounds(main_.editor), {}};
            return false;
        }
        return true;
    }

    SideSlot Side(const Target& target, const RECT& main, const RECT& frame) {
        if (!side_.body) return {};
        const RECT body = Bounds(side_.body);
        if (!Nonempty(body) || body.left < main.right || !Overlaps(body, frame)) throw Unavailable{};
        SideSlot slot{body};
        if (!side_.button || !side_.editor || !side_.access) return slot;
        BOOL offscreen = FALSE;
        Check(side_.button->get_CurrentIsOffscreen(&offscreen));
        if (offscreen) throw Unavailable{};
        const ComposerLayout layout{body, Bounds(side_.editor), Bounds(side_.button)};
        const RECT access = Bounds(side_.access);
        auto dock = ModelTracker::Measure(layout.picker, body, &access, target.dpi, target.native);
        if (!dock || !Nonempty(access) || dock->Left != access.right) return slot;
        slot.bounds = layout.PlaceRing(*dock, target.dpi);
        return slot;
    }

    // Reading the row and model label costs separate provider calls. When
    // stationary, reuse the committed geometry between 150 ms row samples.
    int Scan(const Target& target, const Fix* previous, bool active, bool fast, bool interacting,
             std::shared_ptr<const Fix>& result, bool& notify) {
        const RECT model = main_.button ? Bounds(main_.button) : RECT{};
        const auto now = Tick();
        BOOL offscreen = FALSE;
        if (main_.button && now >= checkRow_) Check(main_.button->get_CurrentIsOffscreen(&offscreen));
        if (main_.button && (!Nonempty(model) || offscreen)) {
            Forget();
            return 25;
        }
        const bool moved = !previous || !EqualRect(&model, &prior_);
        if (!moved) {
            motion_.Reset();
            if (now < checkRow_) return interacting?10:ModelTracker::PollDelay(active, fast);
        }

        const RECT row = Bounds(main_.body);
        // The same button can survive a switch to the single-line prompt.
        // Recheck the editor on each row sample without fetching its text.
        const ComposerLayout layout{row, main_.editor ? Bounds(main_.editor) : RECT{}, model};
        RECT access{};
        if (main_.access && FAILED(main_.access->get_CurrentBoundingRectangle(&access))) main_.access.Reset();
        auto geometry = main_.button ? ModelTracker::Measure(model, row, main_.access ? &access : nullptr,
                                              target.dpi, target.native) : std::optional<Dock>(Dock{});
        if (!geometry) {
            Forget();
            return 25;
        }
        if (moved && main_.button) {
            const RECT again = Bounds(main_.button);
            if (!EqualRect(&again, &model)) {
                motion_.Reset();
                return ModelTracker::PollDelay(active, true);
            }
        }
        RECT frame{};
        if (!GetWindowRect(target.window, &frame) || !Overlaps(frame, main_.button ? model : row))
            throw Unavailable{};
        if (previous && !side_.body && previous->layout.body.right != row.right)
            rediscover_ = std::min(rediscover_, now + 100);
        SideSlot side;
        try {
            side = Side(target, row, frame);
            // Dismissing a question or editing a queued message can restore
            // the full picker without replacing the compact editor's parent.
            // Never wait for the periodic scan to recover that toolbar.
            if (previous && ((!main_.button && !EqualRect(&row, &previous->layout.body)) ||
                (side_.body && !side_.button && !EqualRect(&side.body, &previous->side.body)))) {
                rediscover_ = now;
            }
        } catch (const Unavailable&) {
            // Removing a tab invalidates its UIA nodes between two reads.
            // Publish the primary immediately, without a stale second target.
            side_ = {};
            rediscover_ = now + 125;
        }
        if (main_.button && layout.Place(*geometry, target.dpi) &&
            !motion_.Accept(previous ? &previous->geometry : nullptr, *geometry,
                            !EqualRect(&frame, &lastFrame_), target.dpi, now))
            return SelectorMotion::ConfirmMs;

        String label;
        ModelChoice choice;
        if (main_.button && SUCCEEDED(main_.button->get_CurrentName(&label.value)))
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
                 !EqualRect(&side.body, &previous->side.body) ||
                 !EqualRect(&side.bounds, &previous->side.bounds) ||
                 now - previous->at >= 450 || !choice.Same(previous->sample.Choice);
        const auto wall=UnixMs();
        auto manual=gesture_.match(choice,wall);
        if(!manual&&previous&&previous->manual&&
           (choice.Model.empty()||choice.Same(previous->manual->Choice)||
            partialEffort(choice,previous->manual->Choice)))manual=previous->manual;
        result = std::make_shared<Fix>(Fix{*geometry, layout, {wall, std::move(choice)}, now, std::move(manual), side});
        return interacting?10:ModelTracker::PollDelay(active, fast || notify);
    }
};

} // namespace

std::pair<int,int> ComposerColumns(const std::vector<RECT>& bodies, const std::vector<bool>& tabs) {
    int left = -1, right = -1;
    if (!tabs.empty() && tabs.size()!=bodies.size()) return {-1,-1};
    int tabCount = 0;
    for (int i = 0; i < int(bodies.size()); ++i) {
        const auto& r = bodies[i];
        if (!Nonempty(r)) continue;
        if (!tabs.empty() && tabs[i]) {
            ++tabCount;
            right = i;
            continue;
        }
        if (left < 0 || r.bottom > bodies[left].bottom ||
            (r.bottom == bodies[left].bottom && r.left < bodies[left].left)) left = i;
    }
    if (left < 0) return {-1,-1};
    const auto& row = bodies[left];
    // Never promote a side tab, even while the real main tree is absent
    // or two consecutive tabs coexist during a transition.
    if (tabCount) return {left,tabCount==1 && bodies[right].left>=row.right ? right : -1};
    for (int i = 0; i < int(bodies.size()); ++i) {
        const auto& r = bodies[i];
        if (!Nonempty(r) || r.bottom <= row.top || r.top >= row.bottom ||
            (r.left < row.right && r.right > row.left)) continue;
        if (right < 0 || r.bottom > bodies[right].bottom) right = i;
    }
    if (right >= 0 && bodies[right].left < row.left) std::swap(left,right);
    return {left,right};
}

RECT ComposerLayout::PlaceRing(const Dock& dock, double dpi) const {
    if (!(dpi > 0) || !Nonempty(body) || !Nonempty(editor) || !Nonempty(picker) ||
        !Overlaps(body, editor) || !Overlaps(body, picker) || dock.ComposerRight != body.right ||
        dock.ModelMid < picker.top || dock.ModelMid >= picker.bottom || dock.Left < body.left) return {};
    const auto px = [=](double v) { return LONG(std::nearbyint(v*dpi)); };
    const LONG edge = picker.left - LONG(std::ceil((dock.NativeRing ? 26 : 0)*dock.Scale));
    const LONG free = edge - dock.Left;
    const LONG size = std::min(px(32), free - px(2));
    if (size < px(16)) return {};
    const LONG x = edge - size - std::min(px(4), (free-size)/2);
    const LONG y = dock.Center - size/2;
    RECT ring{x,y,x+size,y+size};
    if (ring.left < dock.Left || ring.right > body.right || ring.top < body.top ||
        ring.bottom > body.bottom || ring.top < editor.bottom) return {};
    return ring;
}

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
                if (!selector.Bind(*item, present, visible, observed, foreground)) {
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
                                                  bool native, bool active, ComposerLayout* layout, SideSlot* side) {
    if (layout) *layout = {};
    if (side) *side = {};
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
    if (side) *side = s.latest->side;
    if (!Nonempty(s.latest->layout.picker)) return {};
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
        !Nonempty(s.latest->layout.picker) || Tick() - s.latest->at >= 450)
        return std::nullopt;
    return s.latest->layout.picker;
}

std::optional<PickerHistory::Reading> ModelTracker::Selection(HWND window,
    std::optional<PickerHistory::Reading>* manual) const {
    auto& s = *state_;
    std::lock_guard lock(s.mutex);
    if(manual)manual->reset();
    if (!s.target || s.target->window != window || !s.latest ||
        !Nonempty(s.latest->layout.picker) || Tick() - s.latest->at >= 600)
        return std::nullopt;
    if(manual)*manual=s.latest->manual;
    return s.latest->sample;
}

} // namespace pulse
