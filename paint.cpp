#include "ui.hpp"
#include <objidl.h>
#include <gdiplus.h>
#include <climits>
#include <memory>
#include <string_view>
#include <utility>

#pragma comment(lib, "gdiplus.lib")

namespace pulse::ui {
namespace {
namespace gp = Gdiplus;
using F = gp::REAL;
using Str = std::wstring_view;

gp::Color rgba(Color c) {
    if (c == None) return gp::Color(0u);
    return gp::Color((c >> 24) ? c : (c | 0xff000000u));
}

gp::RectF bounds(const Box& b) {
    return {F(b.x), F(b.y), F(b.w), F(b.h)};
}

Op& add(Canvas& c, Op::Kind kind, Box box, Color fg, Color bg = None) {
    auto& op = c.ops.emplace_back();
    op.kind = kind;
    op.b = box;
    op.fg = fg;
    op.bg = bg;
    return op;
}

// A frame owns its fonts, avoiding cross-thread GDI+ objects and any
// destructors running after the application's GdiplusShutdown.
class TextTools {
    struct Face {
        bool wide, bold;
        F size;
        std::unique_ptr<gp::Font> font;
    };
    std::vector<Face> faces;
    gp::StringFormat style{gp::StringFormat::GenericTypographic()};
    gp::Graphics& g;

    gp::Font* font(Str s, double size, bool bold) {
        bool wide = std::any_of(s.begin(), s.end(), [](wchar_t ch){ return ch >= 0x2e80; });
        const F em = F(std::max(1.0, size));
        for (const auto& f : faces)
            if (f.wide == wide && f.bold == bold && f.size == em) return f.font.get();
        const wchar_t* name = wide ? L"Microsoft YaHei UI" : bold ? L"Segoe UI Semibold" : L"Segoe UI";
        auto face = std::make_unique<gp::Font>(name, em,
            wide && bold ? gp::FontStyleBold : gp::FontStyleRegular, gp::UnitPixel);
        if (face->GetLastStatus() != gp::Ok)
            face = std::make_unique<gp::Font>(L"Segoe UI", em, bold ? gp::FontStyleBold : gp::FontStyleRegular, gp::UnitPixel);
        faces.push_back({wide, bold, em, std::move(face)});
        return faces.back().font.get();
    }
public:
    explicit TextTools(gp::Graphics& graphics) : g(graphics) {
        // Grayscale AA preserves premultiplied alpha on layered windows.
        g.SetTextRenderingHint(gp::TextRenderingHintAntiAlias);
        style.SetFormatFlags(gp::StringFormatFlagsNoWrap | gp::StringFormatFlagsNoClip |
                             gp::StringFormatFlagsMeasureTrailingSpaces | gp::StringFormatFlagsNoFitBlackBox);
        style.SetTrimming(gp::StringTrimmingEllipsisCharacter);
        style.SetLineAlignment(gp::StringAlignmentCenter);
    }
    double width(Str s, double size, bool bold = false) {
        if (s.empty()) return 0;
        gp::RectF box;
        g.MeasureString(s.data(), int(s.size()), font(s, size, bold), gp::PointF(0, 0), &style, &box);
        return box.Width;
    }
    void label(const Op& op) {
        style.SetAlignment(op.align == Right ? gp::StringAlignmentFar :
            op.align == Center ? gp::StringAlignmentCenter : gp::StringAlignmentNear);
        gp::SolidBrush ink(rgba(op.fg));
        g.DrawString(op.str.data(), int(op.str.size()), font(op.str, op.size, op.bold),
                     bounds(op.b), &style, &ink);
    }
};

// A tiny memory surface supplies font metrics during layout. It never
// acquires or depends on a desktop DC or a monitor's physical resolution.
struct Measure {
    uint32_t pixel{};
    gp::Bitmap bitmap{1,1,4,PixelFormat32bppPARGB,reinterpret_cast<BYTE*>(&pixel)};
    gp::Graphics graphics{&bitmap};
    TextTools text{graphics};
    Measure() { graphics.SetPageUnit(gp::UnitPixel); }
};

bool asciiWord(wchar_t c) {
    return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') ||
           (c >= L'0' && c <= L'9') || c == L'_';
}

// Wrap on a word boundary if possible. Chinese labels and unbroken
// identifiers can use the whole row, even at a narrow window width.
size_t fit(TextTools& m, Str s, double width, double size) {
    size_t lo = 0, hi = std::min(s.size(), size_t(64));
    while (hi < s.size() && m.width(s.substr(0, hi), size) <= width) {
        lo = hi;
        hi = std::min(s.size(), hi * 2);
    }
    while (lo < hi) {
        size_t mid = lo + (hi - lo + 1) / 2;
        if (m.width(s.substr(0, mid), size) <= width) lo = mid;
        else hi = mid - 1;
    }
    if (lo == s.size()) return lo;
    if (lo > 1 && asciiWord(s[lo])) {
        size_t split = lo;
        while (split > 0 && asciiWord(s[split - 1])) --split;
        if (split > 0) lo = split;
    }
    if (lo > 1 && Str(L"，。！？、：；）】》」").find(s[lo]) != Str::npos) --lo;
    if (lo && IS_HIGH_SURROGATE(s[lo-1]) && IS_LOW_SURROGATE(s[lo])) --lo;
    if (lo) return lo;
    return s.size() >= 2 && IS_SURROGATE_PAIR(s[0], s[1]) ? 2u : 1u;
}

void roundedPath(gp::GraphicsPath& path, const gp::RectF& r, F radius) {
    const F diameter = std::min({radius * 2, r.Width, r.Height});
    if (diameter <= .01f) {
        path.AddRectangle(r);
        return;
    }
    const F right = r.X + r.Width - diameter;
    const F bottom = r.Y + r.Height - diameter;
    path.AddArc(r.X,r.Y,diameter,diameter,180.f,90.f);
    path.AddArc(right,r.Y,diameter,diameter,270.f,90.f);
    path.AddArc(right,bottom,diameter,diameter,0.f,90.f);
    path.AddArc(r.X,bottom,diameter,diameter,90.f,90.f);
    path.CloseFigure();
}

void shape(gp::Graphics& g, const Op& op, Color fill) {
    gp::RectF r = bounds(op.b);
    const bool stroke = op.fg != None && op.pen > 0;
    const bool ellipse = op.kind == Op::Ellipse;
    // Borders on panels are inset. Circle and arc bounds name the center
    // of their stroke so that both halves of a progress ring coincide.
    if (!ellipse && stroke) {
        const F inset = F(op.pen * .5);
        r.Inflate(-inset, -inset);
    }
    if (r.Width <= 0 || r.Height <= 0) return;
    gp::GraphicsPath path;
    if (ellipse) path.AddEllipse(r);
    else roundedPath(path, r, F(op.radius));
    if (fill != None) {
        gp::SolidBrush brush(rgba(fill));
        g.FillPath(&brush, &path);
    }
    if (stroke) {
        gp::Pen pen(rgba(op.fg), F(op.pen));
        pen.SetLineJoin(gp::LineJoinRound);
        g.DrawPath(&pen, &path);
    }
}

void strokePath(gp::Graphics& g, gp::GraphicsPath& path, Color color, F weight) {
    gp::Pen pen(rgba(color), weight);
    pen.SetLineJoin(gp::LineJoinRound);
    pen.SetStartCap(gp::LineCapRound);
    pen.SetEndCap(gp::LineCapRound);
    g.DrawPath(&pen, &path);
}

void series(gp::Graphics& g, const Op& op) {
    if (op.points.size() < 2 || (op.bezier && op.points.size() % 3 != 1)) return;
    std::vector<gp::PointF> points;
    points.reserve(op.points.size());
    for (auto p : op.points) points.emplace_back(F(op.b.x + p.x), F(op.b.y + p.y));
    gp::GraphicsPath curve;
    if (op.bezier) curve.AddBeziers(points.data(), int(points.size()));
    else curve.AddLines(points.data(), int(points.size()));
    if (op.bg != None && op.b.h > 0) {
        gp::GraphicsPath area;
        area.AddPath(&curve, FALSE);
        const F base = F(op.b.y + op.b.h);
        area.AddLine(points.back().X, base, points.front().X, base);
        area.CloseFigure();
        if (op.bezier) {
            gp::SolidBrush fill(rgba(op.bg));
            g.FillPath(&fill, &area);
        } else {
            gp::LinearGradientBrush fill(gp::PointF(0, F(op.b.y)), gp::PointF(0, base),
                                         rgba(op.bg), gp::Color(op.bg & 0xffffffu));
            g.FillPath(&fill, &area);
        }
    }
    if (op.fg != None && op.pen > 0) strokePath(g, curve, op.fg, F(op.pen));
}

// Paths use the original 24-by-24 icon grid and round caps at every DPI.
void glyph(gp::Graphics& g, const Op& op) {
    const auto state = g.Save();
    g.TranslateTransform(F(op.b.x), F(op.b.y));
    g.ScaleTransform(F(op.b.w / 24), F(op.b.h / 24));
    gp::GraphicsPath p;
    auto line = [&](std::initializer_list<gp::Point> points){
        p.StartFigure();
        p.AddLines(points.begin(), int(points.size()));
    };
    auto circle = [&](int x, int y, int r){
        p.StartFigure();
        p.AddEllipse(x-r, y-r, 2*r, 2*r);
    };
    const S& n = op.str;
    if (n == L"pulse") line({{1,12},{6,12},{9,4},{14,20},{17,12},{23,12}});
    else if (n == L"token") {
        p.AddBezier(4,6, 4,1, 20,1, 20,6);
        p.AddBezier(20,6, 20,11, 4,11, 4,6);
        p.CloseFigure();
        p.AddLine(4,6,4,18);
        p.AddBezier(4,18, 4,23, 20,23, 20,18);
        p.AddLine(20,18,20,6);
        p.StartFigure();
        p.AddBezier(4,12, 4,17, 20,17, 20,12);
    } else if (n == L"route") {
        circle(6,4,3); circle(18,4,3); circle(6,20,3);
        line({{6,7},{6,17}});
        line({{18,7},{18,9}});
        p.AddBezier(18,9,18,11,17,12,15,12);
        p.AddLine(15,12,9,12);
        p.AddBezier(9,12,7,12,6,13,6,15);
    } else if (n == L"warning" || n == L"info") {
        circle(12,12,10);
        if (n == L"warning") {
            line({{12,7},{12,13}});
            p.StartFigure(); p.AddLine(12.f,16.f,12.f,16.4f);
        } else {
            line({{12,11},{12,17}});
            p.StartFigure(); p.AddLine(12.f,7.f,12.f,7.25f);
        }
    } else if (n == L"trend") {
        line({{2,17},{9,10},{14,14},{22,5}});
        line({{15,5},{22,5},{22,12}});
    } else if (n == L"up") line({{6,15},{12,9},{18,15}});
    else if (n == L"down") line({{6,9},{12,15},{18,9}});
    else if (n == L"right") line({{9,6},{15,12},{9,18}});
    else if (n == L"arrow") {
        line({{6,18},{18,6}}); line({{6,6},{18,6},{18,18}});
    } else if (n == L"pie") {
        p.AddArc(3.3f,2.7f,18.f,18.f,-104.8f,-240.4f);
        p.AddLine(21,14,10,14); p.CloseFigure();
        p.AddArc(5,2,18,18,270.f,90.f); p.AddLine(23,11,14,11); p.CloseFigure();
    } else if (n == L"quota") {
        p.AddArc(2.5f,3.46f,19.f,19.f,161.33f,217.34f);
        line({{12,14},{17,8}}); circle(12,15,2); line({{6,20},{18,20}});
    } else if (n == L"clock") {
        circle(12,12,10); line({{12,6},{12,12},{16,14}});
    } else if (n == L"cal") {
        roundedPath(p, {2.f,5.f,20.f,16.f}, 2);
        line({{7,2},{7,8}}); line({{17,2},{17,8}}); line({{3,11},{21,11}});
    } else if (n == L"back") {
        line({{20,12},{4,12}}); line({{11,5},{4,12},{11,19}});
    } else if (n == L"close") {
        line({{5,5},{19,19}}); line({{5,19},{19,5}});
    } else if (n == L"min") line({{5,12},{19,12}});
    else if (n == L"pin") {
        line({{8,4},{20,4},{20,6},{18,8},{18,13},{21,16},{7,16},{10,13},{10,8},{8,6}});
        p.CloseFigure(); line({{14,16},{14,22}});
    } else if (n == L"more") {
        for (int y : {6,12,18}) line({{4,y},{20,y}});
    } else if (n == L"check") line({{4,12},{10,18},{20,6}});
    else if (n == L"chat") {
        p.AddLine(4,3,20,3); p.AddArc(18,3,4,4,270.f,90.f);
        p.AddLine(22,5,22,16); p.AddArc(18,14,4,4,0.f,90.f);
        p.AddLine(20,18,10,18); p.AddLine(10,18,4,22); p.AddLine(4,22,4,18);
        p.AddArc(2,14,4,4,90.f,90.f); p.AddLine(2,16,2,5);
        p.AddArc(2,3,4,4,180.f,90.f); p.CloseFigure();
    } else if (n == L"chart") {
        line({{4,20},{4,12}}); line({{10,20},{10,4}});
        line({{16,20},{16,8}}); line({{22,20},{22,16}});
    } else if (n == L"refresh") {
        p.AddArc(3.35f,3.9f,17.f,17.f,-16.4f,-310.8f);
        line({{20,4},{20,10},{14,10}});
    } else if (n == L"target") {
        circle(12,12,9); circle(12,12,3);
        line({{12,1},{12,5}}); line({{12,19},{12,23}});
        line({{1,12},{5,12}}); line({{19,12},{23,12}});
    } else if (n == L"grip") {
        for (F x : {9.f,15.f}) for (F y : {5.f,12.f,19.f}) {
            p.StartFigure(); p.AddLine(x,y,x,y+.2f);
        }
    }
    strokePath(g,p,op.fg,n == L"grip" ? 3.f : 2.f);
    g.Restore(state);
}

bool visible(const Op& op, double width, double height) {
    const Box& b = op.b;
    const Box& clip = op.clip;
    const double margin = std::max(1., op.pen);
    double x = 0, y = 0;
    if (clip.w > 0) {
        x = std::max(0., clip.x); y = std::max(0., clip.y);
        width = std::min(width, clip.x + clip.w);
        height = std::min(height, clip.y + clip.h);
    }
    return width > x && height > y &&
           std::max(b.x,b.x+b.w) >= x-margin && std::min(b.x,b.x+b.w) <= width+margin &&
           std::max(b.y,b.y+b.h) >= y-margin && std::min(b.y,b.y+b.h) <= height+margin;
}
} // namespace

void Canvas::rect(double x,double y,double w,double h,Color fill,double radius,Color edge,double pen) {
    auto& o = add(*this, Op::Rect, {x,y,w,h}, edge, fill);
    o.radius = radius;
    o.pen = pen;
}

void Canvas::line(double x,double y,double x2,double y2,Color color,double pen) {
    auto& o = add(*this, Op::Line, {x,y,x2-x,y2-y}, color);
    o.pen = pen;
}

void Canvas::ellipse(double x,double y,double w,double h,Color fill,Color edge,double pen) {
    auto& o = add(*this, Op::Ellipse, {x,y,w,h}, edge, fill);
    o.pen = pen;
}

void Canvas::arc(double x,double y,double w,double h,double startDeg,double sweepDeg,Color color,double pen) {
    auto& o = add(*this, Op::Arc, {x,y,w,h}, color);
    o.start = startDeg;
    o.sweep = sweepDeg;
    o.pen = pen;
}

void Canvas::text(double x,double y,double w,double h,const S& label,double size,Color color,bool bold,Align a) {
    auto& o = add(*this, Op::Label, {x,y,w,h}, color);
    o.str = label;
    o.size = size;
    o.bold = bold;
    o.align = a;
}

void Canvas::icon(double x,double y,double size,const S& name,Color color) {
    auto& o = add(*this, Op::Icon, {x,y,size,size}, color);
    o.str = name;
    o.size = size;
}

void Canvas::bar(double x,double y,double w,double h,double percent,Color color,Color track) {
    rect(x,y,w,h,track,h/2);
    if (percent > 0) rect(x,y,w*std::min(1.,percent/100),h,color,h/2);
}

double measure(const S& s,double size,bool bold) {
    if (s.empty()) return 0;
    Measure context;
    return context.text.width(s,size,bold);
}

struct TextMetrics::Impl : Measure {};
TextMetrics::TextMetrics() : impl(std::make_unique<Impl>()) {}
TextMetrics::~TextMetrics() = default;
double TextMetrics::width(const S& s,double size,bool bold) const {
    return impl->text.width(s,size,bold);
}

double Canvas::note(double x,double y,double w,const S& label,double size,Color color) {
    if (label.empty() || w <= 0) return 0;
    const double row = size + 7;
    double used = 0;
    Measure context;
    Str rest(label);
    for (;;) {
        const auto br = rest.find_first_of(L"\n\r");
        auto paragraph = rest.substr(0,br);
        if (paragraph.empty()) used += row;
        while (!paragraph.empty()) {
            const auto n = fit(context.text, paragraph, std::max(1.,w-.5), size);
            text(x,y+used,w,row,S(paragraph.substr(0,n)),size,color);
            used += row;
            paragraph.remove_prefix(n);
            while (!paragraph.empty() && paragraph.front() == L' ') paragraph.remove_prefix(1);
        }
        if (br == Str::npos) break;
        const bool crlf = rest[br] == L'\r' && br + 1 < rest.size() && rest[br+1] == L'\n';
        rest.remove_prefix(br + (crlf ? 2 : 1));
    }
    return used;
}

void Canvas::hit(double x,double y,double w,double h,Action action,int arg,const S& tip,const S& value,Color hover) {
    const Box box{x,y,w,h};
    hits.push_back({box, action, arg, tip, value, hover});
    if (hover != None) {
        auto& o = add(*this, Op::Hot, box, None, hover);
        o.hit = int(hits.size()-1);
        o.radius = 8;
    }
}

void Canvas::button(double x,double y,double w,double h,const S& title,Action action,int arg,
                    const S& tip,Color bg,Color fg,const S& value) {
    rect(x,y,w,h,bg,8);
    hit(x,y,w,h,action,arg,tip,value,bg == 0x233045 ? 0x304460 : 0x303136);
    text(x+4,y,w-8,h,title,12,fg,true,Center);
}

size_t Canvas::tile(double x,double y,double w,Color fill,double radius) {
    rect(x,y,w,0,fill,radius);
    return ops.size()-1;
}

void Canvas::end(size_t index,double bottom) {
    if (index < ops.size()) ops[index].b.h = std::max(0., bottom - ops[index].b.y);
}

void render(Image& image,int w,int h,double scale,const Canvas& canvas,int hovered,int pressed,int focused) {
    if (w <= 0 || h <= 0 || scale <= 0 || w > INT_MAX/4) {
        image.w = image.h = 0;
        return;
    }
    image.w = w; image.h = h;
    const size_t count = size_t(w) * h;
    uint32_t* pixels = image.external;
    if (!pixels) {
        if (image.pixels.capacity() < count || image.pixels.capacity() > count * 2)
            std::vector<uint32_t>(count).swap(image.pixels);
        else image.pixels.resize(count);
        pixels = image.pixels.data();
    }
    std::fill_n(pixels,count,0u);
    gp::Bitmap bitmap(w,h,w*4,PixelFormat32bppPARGB,reinterpret_cast<BYTE*>(pixels));
    gp::Graphics g(&bitmap);
    g.SetPageUnit(gp::UnitPixel);
    g.SetSmoothingMode(gp::SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(gp::PixelOffsetModeHalf);
    g.ScaleTransform(F(scale),F(scale));
    TextTools tools(g);
    Box clip{};
    for (const Op& op : canvas.ops) {
        if (!visible(op,w/scale,h/scale)) continue;
        const Box& b = op.b;
        if (op.kind != Op::Line && (b.w <= 0 || b.h <= 0)) continue;
        if (op.kind == Op::Hot && op.hit != hovered && op.hit != focused && op.hit != pressed) continue;
        const Box& next = op.clip;
        if (clip.x != next.x || clip.y != next.y || clip.w != next.w || clip.h != next.h) {
            clip = next;
            if (clip.w > 0) g.SetClip(bounds(clip));
            else g.ResetClip();
        }
        switch (op.kind) {
        case Op::Rect: case Op::Ellipse:
            shape(g,op,op.bg);
            break;
        case Op::Hot:
            shape(g,op,pressed == op.hit ? 0x3C5272 : focused == op.hit ? 0x374863 : op.bg);
            break;
        case Op::Line: {
            gp::Pen pen(rgba(op.fg),F(op.pen));
            g.DrawLine(&pen,F(b.x),F(b.y),F(b.x+b.w),F(b.y+b.h));
            break;
        }
        case Op::Arc: {
            gp::Pen pen(rgba(op.fg),F(op.pen));
            if (!op.flatEnds) {
                pen.SetStartCap(gp::LineCapRound);
                pen.SetEndCap(gp::LineCapRound);
            }
            g.DrawArc(&pen,bounds(b),F(op.start),F(op.sweep));
            break;
        }
        case Op::Icon: glyph(g,op); break;
        case Op::Label: if (!op.str.empty()) tools.label(op); break;
        case Op::Series: series(g,op); break;
        }
    }
}

bool savePng(const Image& image,const S& file) {
    if (image.w <= 0 || image.h <= 0 || image.w > INT_MAX/4) return false;
    if (!image.external && image.pixels.size() < size_t(image.w) * image.h) return false;
    auto data = image.external ? image.external : const_cast<uint32_t*>(image.pixels.data());
    gp::Bitmap bitmap(image.w,image.h,image.w*4,PixelFormat32bppPARGB,reinterpret_cast<BYTE*>(data));
    UINT count = 0,bytes = 0;
    if (gp::GetImageEncodersSize(&count,&bytes) != gp::Ok || bytes == 0) return false;
    std::vector<BYTE> storage(bytes);
    auto codecs = reinterpret_cast<gp::ImageCodecInfo*>(storage.data());
    if (gp::GetImageEncoders(count,bytes,codecs) != gp::Ok) return false;
    for (UINT i=0; i<count; ++i)
        if (IsEqualGUID(codecs[i].FormatID,gp::ImageFormatPNG))
            return bitmap.Save(file.c_str(),&codecs[i].Clsid) == gp::Ok;
    return false;
}
} // namespace pulse::ui
