#pragma once
namespace pl::mod { class ModContext; }
namespace map3d::menu {
bool registerSettings(pl::mod::ModContext&) noexcept;
void unregisterSettings() noexcept;
}
