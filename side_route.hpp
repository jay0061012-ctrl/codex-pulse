#pragma once
#include <string>

namespace pulse {

// Called on the feed worker while a second composer is present. Never guess
// from titles, activity, or the list of conversations visited in the window.
std::wstring ActiveSideRoute(const std::wstring& home, const std::wstring& mainId);

} // namespace pulse
