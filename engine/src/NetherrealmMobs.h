#pragma once
// Map lines about some of the monsters only (NetherrealmMobs.cpp).
#include "tob/Netherrealm.h"

#include <optional>
#include <string>

namespace tob {

std::optional<MapLine::Mobs> mobsOf(const std::string& text);
// The monsters a counted line is about: "Magic and Rare monsters ..."; every one when it names none.
unsigned ranksOf(const std::string& text);

} // namespace tob
