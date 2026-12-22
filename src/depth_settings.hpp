#pragma once
#include <algorithm>
#include <charconv>
#include <compare>
#include <optional>
#include <string_view>
namespace map3d::depth {
inline constexpr int minimum=-64, maximum=256, defaultY=60;
struct Settings {int startY=defaultY; bool automatic=false; auto operator<=>(const Settings&) const = default;};
inline std::optional<int> parseY(std::string_view text) noexcept {
 int y=0;auto result=std::from_chars(text.data(),text.data()+text.size(),y);
 if(result.ec!=std::errc{}||result.ptr!=text.data()+text.size()||y<minimum||y>maximum)return {};
 return y;
}
inline int effective(Settings s,int minY,int maxY,int automaticY) noexcept {
 return std::clamp(s.automatic?automaticY:s.startY,minY,maxY-1);
}
}
