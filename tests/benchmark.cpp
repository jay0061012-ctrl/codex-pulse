// Opt-in offscreen benchmark. Reads the same local catalog as the desktop
// companion, but never starts it, creates a window, or writes user data.
// Run a fresh process for each round: benchmark.exe [sequence|direct] [--observer]
// In observer mode, read the counters externally and send "continue" per stage.
#include "../window.hpp"
#include <objidl.h>
#include <gdiplus.h>
#include <psapi.h>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string_view>

#pragma comment(lib, "psapi.lib")

namespace {
constexpr double scale = 2.5;
constexpr double mib = 1024. * 1024.;
const char* step = "runtime";
const ULONGLONG start = GetTickCount64();

void sample(const char* label, bool observer, const pulse::Bitmap* buffer = nullptr) {
    step = label;
    Sleep(300);
    int width = 0, height = 0;
    if (buffer) {
        const auto& image = buffer->image;
        width = image.w;
        height = image.h;
        if (!image.external || width <= 0 || height <= 0 ||
            (width >= 820 && !(image.external[size_t(height / 2) * width + width / 2] >> 24)))
            throw std::runtime_error("surface");
    }
    if (observer) {
        std::printf("%s|%d|%d|%llu\n", step, width, height, GetTickCount64() - start);
        std::fflush(stdout);
        char command[32]{};
        if (!std::fgets(command, sizeof command, stdin) || std::strcmp(command,"continue\n"))
            throw std::runtime_error("observer");
        return;
    }
    for (int i = 1; i <= 3; ++i) {
        PROCESS_MEMORY_COUNTERS_EX2 counters{};
        counters.cb = sizeof counters;
        if (!GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                                   sizeof counters) || !counters.PrivateWorkingSetSize ||
            counters.PrivateWorkingSetSize > counters.WorkingSetSize)
            throw std::runtime_error("counters");
        std::printf("%s,%d,%d,%d,%.3f,%.3f,%.3f\n", step, i, width, height,
                    counters.WorkingSetSize / mib, counters.PrivateUsage / mib, counters.PrivateWorkingSetSize / mib);
        std::fflush(stdout);
        if (i < 3) Sleep(120);
    }
}

void run(bool direct, bool observer) {
    using namespace pulse;
    if (!observer) std::puts("Stage,Sample,WidthPx,HeightPx,WorkingSetMiB,PrivateBytesMiB,PrivateWorkingSetMiB");
    sample("runtime", observer);
    step = "catalog";
    Catalog catalog(ui::dataHome());
    catalog.Refresh();
    const auto view = catalog.Read(L"", ui::nowMs());
    if (!view.Current) throw std::runtime_error("catalog");
    sample("catalog",observer);

    // The 2.9.8 benchmark measures four 26-DIP cells, excluding the
    // enclosing host's margins. This strip remains alive through all stages.
    step = "compact";
    Bitmap strip;
    ui::Layout compact;
    auto highlight = [&](int index) {
        compact.reset();
        ui::strip(compact.frame,view,104,26,26,index,true,ui::nowMs());
        strip.draw(260,65,scale,compact);
    };
    highlight(0);
    sample("compact",observer,&strip);

    if (!direct) {
        constexpr const char* names[]{"hover1","hover2","hover3","hover4"};
        for (int i = 1; i <= 4; ++i) {
            step = names[i-1];
            highlight(i);
            ui::Layout card;
            const double h = std::ceil(ui::flyout(card.content,view,i,ui::nowMs())) + 1;
            card.card(h);
            Bitmap bitmap;
            bitmap.draw(820,int(std::ceil(h * scale)),scale,card);
            sample(step,observer,&bitmap);
        }
    }

    step = "panel";
    highlight(0);
    {
        ui::State state;
        ui::Layout panel;
        const auto now = ui::nowMs();
        panel.content.height = ui::body(panel.content,view,state,now);
        panel.dashboard(view,state,now,812);
        Bitmap bitmap;
        bitmap.draw(890,2030,scale,panel);
        sample("panel",observer,&bitmap);
    }
    // Let the normal destructors release the panel. No working set trimming.
    Sleep(1200);
    sample("collapsed",observer,&strip);
}
} // namespace

int main(int argc, char** argv) {
    bool direct = false, observer = false;
    for (int i = 1; i < argc; ++i) {
        std::string_view arg(argv[i]);
        if (arg == "direct") direct = true;
        else if (arg == "--observer") observer = true;
        else if (arg != "sequence") return 2;
    }
    if (FAILED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED))) return 3;
    Gdiplus::GdiplusStartupInput params;
    ULONG_PTR token{};
    int result = 0;
    if (Gdiplus::GdiplusStartup(&token,&params,nullptr) == Gdiplus::Ok) {
        try { run(direct,observer); }
        catch (...) {
            // Avoid logging paths, session identifiers, text, or exception details.
            std::printf("FAIL|%s|benchmark\n",step);
            result = 1;
        }
        Gdiplus::GdiplusShutdown(token);
    } else result = 4;
    CoUninitialize();
    return result;
}
