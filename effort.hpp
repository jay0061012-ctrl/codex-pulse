#pragma once
#include "routing.hpp"
#include <optional>

namespace pulse {
inline bool partialEffort(const ModelChoice& current,const ModelChoice& expected){
    return current.Model==expected.Model&&current.Mode==RunMode::Unknown&&current.Effort.empty();
}
// A changed label alone is not evidence of a user selection. This short
// transaction starts on the model selector, requires an activation of an
// identified strength option, and ends on the corresponding new picker value.
struct EffortGesture {
    ModelChoice original;
    std::wstring option;
    int64_t opened=0,selected=0;
    bool watching(int64_t now)const{
        return opened>0&&now>=opened&&now-opened<=30000&&(!selected||now-selected<=1500);
    }
    void open(const ModelChoice& choice,int64_t now){
        *this={};
        if(choice.Mode!=RunMode::Standard||choice.Model.empty()||choice.Effort.empty())return;
        original=choice;opened=now;
    }
    static std::wstring label(std::wstring_view text){
        if(text.empty()||text.size()>250)return {};
        text=text.substr(0,text.find_first_of(L"\r\n"));
        while(!text.empty()&&(text.front()==L' '||text.front()==L'✓'||text.front()==L'\u00a0'))text.remove_prefix(1);
        while(!text.empty()&&(text.back()==L' '||text.back()==L'✓'||text.back()==L'\u00a0'))text.remove_suffix(1);
        auto value=ModelChoice::ParsePicker(L"gpt-1 "+std::wstring(text));
        if(value.Mode!=RunMode::Standard)return {};
        return value.Effort;
    }
    void pick(const std::wstring& value,int64_t now){
        if(watching(now)&&!value.empty()&&value!=original.Effort){
            option=value;selected=now;
        }else *this={};
    }
    std::optional<PickerHistory::Reading> match(const ModelChoice& after,int64_t now){
        if(!watching(now)){*this={};return {};}
        if(after.Model.empty()||after.Same(original)||partialEffort(after,original))return {};
        const bool ok=selected&&after.Model==original.Model&&after.Mode==RunMode::Standard&&after.Effort==option;
        auto at=selected;*this={};
        if(ok)return PickerHistory::Reading{at,after};
        return {};
    }
};
// Per visible conversation only. A temporary loss of UIA does not make a
// later automatic change user-selected, or discard the last confirmed value.
struct EffortOverride {
    int64_t since=0,accepted=0;
    ModelChoice choice;
    void clear(int64_t now){since=now;accepted=0;choice={};}
    void observe(const ModelChoice& current,const std::optional<PickerHistory::Reading>& selected){
        if(selected&&selected->At>since&&selected->At>accepted&&selected->Choice.Same(current)){
            accepted=selected->At;choice=current;
        }
        if(!current.Model.empty()&&!choice.Same(current)&&!partialEffort(current,choice))choice={};
    }
    bool applies(const ModelChoice& picker,const ModelChoice& guard)const{
        return accepted>0&&choice.Same(picker)&&!guard.Model.empty()&&guard.Model==picker.Model&&
            guard.Mode==RunMode::Standard&&picker.Mode==RunMode::Standard&&guard.EffortDiffers(picker);
    }
};
}
