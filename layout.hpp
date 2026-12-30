#pragma once
#include "ui.hpp"
namespace pulse::ui {
struct Layout {
    Canvas content, frame;
    Box port, thumb;
    double scroll{}, limit{};
    int hovered=-1, pressed=-1, focus=-1;
    void reset();
    void dashboard(const View& view,const State& state,int64_t now,double height);
    void card(double height,bool highlight=false);
    int at(double x,double y,bool actionOnly=false) const;
    bool cycle(int dir);
    bool scrollTo(double position);
private:
    void add(double x,double y,double width,double height,bool showBar);
};
struct Anchor {
    int dx=0,dy=0;
    void load(const S& dir,State& state);
    void save(const S& dir,const State& state) const;
};
int64_t nowMs();
S environment(const wchar_t* name);
S userDirectory(bool local);
S dataHome();
S fromUtf8(const std::string& text);
bool writePref(const S& dir,const S& name,const std::string& data);
}
