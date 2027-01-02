#pragma once

#include "tob/Build.h"

#include <map>
#include <mutex>
#include <optional>
#include <string>

namespace tob {

// Config "medium events per second: <Medium>": the events of every Full DPS part for a part worked out again with them
// (pooledMediumEvents, FullDps.cpp).
inline constexpr const char* kMediumEventsVar = "medium events per second: ";

// Each part of a Full DPS asks for the stacks the other skills keep up (LoadContext::fullDpsNumbed), each a load and a
// calculation of its own, and they are the same for every part: worked out once while the parts are. Set by fullDps on
// each part's thread; none elsewhere. What a pass read of the Config is kept with it: every part that uses the pass logs that
// as if it had worked it out, so the log (ConfigReadLog: the first value read wins) does not hang on which part was first.
struct NumbedPasses {
    struct Pass {
        std::optional<BuildState::PublishedNumbed> found;
        double wiltPerSecond = 0.0;   // worked out only when the build counts it
        ConfigReadLog::Reads reads;   // empty when nothing is logged
    };
    std::mutex mutex;
    std::map<std::string, Pass> known;   // by the skill and the skill slots' count
};
inline thread_local NumbedPasses* tNumbedPasses = nullptr;

} // namespace tob
