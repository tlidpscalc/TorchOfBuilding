include(FetchContent)
FetchContent_Declare(nlohmann_json
    URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(nlohmann_json)

# The engine's compiled files, linked as they are (2026-12-22). As a static library every edit wrote all of them a second
# time into tob_engine.lib: 167 MB in Release for a one-file change of 23 MB, 265 MB in Debug.
add_library(tob_engine_objects OBJECT
    src/Tags.cpp
    src/ModDB.cpp
    src/ModParser.cpp
    src/ModParserLine.cpp
    src/ModParserPreprocess.cpp
    src/ModParserRaw.cpp
    src/ModParserRecovery.cpp
    src/ModParserDefenceLines.cpp
    src/ModParserRulesOffence.cpp
    src/ModParserRulesDefence.cpp
    src/ModParserRulesAilments.cpp
    src/ModParserWholeBlessings.cpp
    src/ModParserWholeHeroes.cpp
    src/ModParserWholeMinions.cpp
    src/ModParserWholeGear.cpp
    src/ParserRegex.cpp
    src/Calc.cpp
    src/GameData.cpp
    src/AreaMap.cpp
    src/Barrier.cpp
    src/Build.cpp
    src/Talents.cpp
    src/SkillDps.cpp
    src/FullDps.cpp
    src/Defence.cpp
    src/HitSurvival.cpp
    src/MinionDefence.cpp
    src/Dummy.cpp
    src/DummyColdStart.cpp
    src/DummyChance.cpp
    src/Upgrades.cpp
    src/UpgradeSets.cpp
    src/Netherrealm.cpp
    src/NetherrealmMobs.cpp
    src/VoidChart.cpp
    src/Loadouts.cpp
    src/Versions.cpp
    src/EmptyEntries.cpp
    src/Pactspirits.cpp
    src/SkillCopies.cpp
    src/WeaponFit.cpp
    src/StrongestCopy.cpp
    src/mechanics/Ailments.cpp
    src/mechanics/Anger.cpp
    src/mechanics/Areas.cpp
    src/mechanics/Attacks.cpp
    src/mechanics/Blessings.cpp
    src/mechanics/DefenceStates.cpp
    src/mechanics/DefenceUses.cpp
    src/mechanics/NewGod.cpp
    src/mechanics/StackLoss.cpp
    src/mechanics/Chains.cpp
    src/mechanics/BonusShares.cpp
    src/mechanics/Buffs.cpp
    src/mechanics/Channelling.cpp
    src/mechanics/Context.cpp
    src/mechanics/Dirges.cpp
    src/mechanics/Elixirs.cpp
    src/mechanics/EnemyDebuffs.cpp
    src/mechanics/Escapist.cpp
    src/mechanics/HeroTraits.cpp
    src/mechanics/Hit.cpp
    src/mechanics/Tides.cpp
    src/mechanics/HolyDomain.cpp
    src/mechanics/IllOmen.cpp
    src/mechanics/Legendaries.cpp
    src/mechanics/LifeSwing.cpp
    src/mechanics/Magazine.cpp
    src/mechanics/Magi.cpp
    src/mechanics/Projectiles.cpp
    src/mechanics/Reflected.cpp
    src/mechanics/Rosa.cpp
    src/mechanics/Sentries.cpp
    src/mechanics/ShadowStrike.cpp
    src/mechanics/DefenceSheet.cpp
    src/mechanics/Sheet.cpp
    src/mechanics/SpacetimeIllusion.cpp
    src/mechanics/Speed.cpp
    src/mechanics/SpellBurst.cpp
    src/mechanics/Tangles.cpp
    src/mechanics/Terra.cpp
    src/mechanics/Troops.cpp
    src/mechanics/Vendetta.cpp
    src/mechanics/Counts.cpp
    src/load/Config.cpp
    src/load/Filled.cpp
    src/load/Follower.cpp
    src/load/CastEffects.cpp
    src/load/Gear.cpp
    src/load/Hero.cpp
    src/load/Minions.cpp
    src/load/Pactspirits.cpp
    src/load/Skills.cpp
    src/load/Slates.cpp
    src/load/Talents.cpp
)

target_include_directories(tob_engine_objects PUBLIC include PRIVATE src)
target_compile_features(tob_engine_objects PUBLIC cxx_std_20)
target_link_libraries(tob_engine_objects PUBLIC nlohmann_json::nlohmann_json)

# One precompiled header for the engine (2026-11-09): the json library and the standard headers most files use, parsed
# once instead of in each of the 59 files. Only headers that never change go here, so editing an engine header still
# rebuilds just the files that include it. The public headers name json through <nlohmann/json_fwd.hpp>; the .cpp
# files that use it include <nlohmann/json.hpp> themselves (the build still works without this header).
target_precompile_headers(tob_engine_objects PRIVATE
    <nlohmann/json.hpp>
    <algorithm> <array> <cmath> <deque> <format> <functional> <map> <optional> <regex> <set> <sstream> <string>
    <string_view> <unordered_map> <vector>)

# What everything else links: the files above and their settings, passed on through the libraries that use it.
add_library(tob_engine INTERFACE)
# With GCC the precompiled header (.gch) is listed among the objects too, and the linker can't read it.
target_link_libraries(tob_engine INTERFACE tob_engine_objects
    "$<FILTER:$<TARGET_OBJECTS:tob_engine_objects>,EXCLUDE,\\.gch$>")
