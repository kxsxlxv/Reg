#include "launcher/LauncherConfig.hpp"
#include <type_traits>
static_assert(std::is_nothrow_move_assignable_v<reg::launcher::Profile>);
static_assert(std::is_nothrow_swappable_v<std::string>);
static_assert(std::is_same_v<decltype(reg::launcher::saveProfile),void(const std::string&, const reg::launcher::Profile&, reg::launcher::ProfileWriteMode)>);
