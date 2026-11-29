#pragma once
#include <string_view>
namespace thief {
enum class GameMode { FullVr, CinemaGame };
inline constexpr GameMode gameModeFromName(std::string_view name){
 return name=="cinema_game"?GameMode::CinemaGame:GameMode::FullVr;
}
}
