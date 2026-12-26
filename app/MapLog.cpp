#include "MapLog.h"

#include <algorithm>
#include <charconv>
#include <functional>
#include <utility>

namespace gamelog {

namespace {

// The text between "key [" and the line's last "]"; nothing when the line has no such key.
std::optional<std::string_view> field(std::string_view line, std::string_view key) {
    const std::size_t at = line.find(key);
    if (at == std::string_view::npos) return std::nullopt;
    const std::size_t from = at + key.size(), to = line.rfind(']');
    if (to == std::string_view::npos || to < from) return std::nullopt;
    return line.substr(from, to - from);
}

int number(std::string_view text, int otherwise) {
    while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
    int value = otherwise;
    std::from_chars(text.data(), text.data() + text.size(), value);
    return value;
}

}  // namespace

std::string withoutMarkup(std::string_view text) {
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        // A tag: "<p>", "</p>", "<e id=507>". A lone "<" stays.
        const bool tag = text[i] == '<' && i + 1 < text.size() && (text[i + 1] == '/' || (text[i + 1] >= 'a' && text[i + 1] <= 'z'));
        const std::size_t end = tag ? text.find('>', i) : std::string_view::npos;
        if (end == std::string_view::npos) out += text[i];
        else i = end;
    }
    return out;
}

void MapReader::endBlock() {
    if (hasId_ && hasText_) entry_.modifiers.push_back(modifier_);
    modifier_ = {};
    hasId_ = hasText_ = false;
}

std::optional<MapEntry> MapReader::feed(std::string_view line) {
    constexpr std::string_view kLevel = "LevelMgr@ LevelUid, LevelType, LevelId =";
    if (const std::size_t at = line.find(kLevel); at != std::string_view::npos) {
        reset();
        std::string_view rest = line.substr(at + kLevel.size());
        while (!rest.empty() && rest.front() == ' ') rest.remove_prefix(1);
        const std::size_t space = rest.find(' ');
        if (space == std::string_view::npos) return std::nullopt;
        if (number(rest.substr(space + 1), -1) == 0) {
            entry_.town = true;
            return entry_;
        }
        entering_ = true;
        return std::nullopt;
    }
    if (!entering_) return std::nullopt;
    constexpr std::string_view kSceneLevel = "AttrUtils:SetSceneLv =";
    if (const std::size_t at = line.find(kSceneLevel); at != std::string_view::npos) {
        entry_.level = number(line.substr(at + kSceneLevel.size()), 0);
    } else if (line.find("NetGameMgr:OnEnterAreaEnd") != std::string_view::npos) {
        endBlock();
        const MapEntry read = entry_;
        reset();
        if (read.plane > 0) return read;   // another kind of area has no plane
    } else if (line.ends_with("AffixInfos")) {
        modifiers_ = true;
    } else if (modifiers_) {
        // Only the blocks of their own: the tree dump's lines start with "|".
        if (line.starts_with("[")) {
            endBlock();
        } else if (line.starts_with("+Id [")) {
            if (hasId_) endBlock();
            hasId_ = true;
            if (const auto id = field(line, "+Id [")) std::from_chars(id->data(), id->data() + id->size(), modifier_.id);
        } else if (line.starts_with("+DangerNumbers+")) {
            if (line.find("[4301]") != std::string::npos) modifier_.danger = 2;
            else if (line.find("[4302]") != std::string::npos) modifier_.danger = 1;
        } else if (line.starts_with("+Description [")) {
            if (hasText_) endBlock();
            hasText_ = true;
            if (const auto text = field(line, "+Description [")) modifier_.text = withoutMarkup(*text);
        }
    } else {
        for (const auto& [name, kept] : {std::pair{std::string_view("+KeyType ["), &key_}, std::pair{std::string_view("+value ["), &value_}}) {
            const auto text = field(line, name);
            if (!text) continue;
            // "+3+KeyType [...]" starts the list's third item, "| +value [...]" goes on with it.
            const std::size_t at = line.find(name);
            if (at > 0 && line[at - 1] >= '0' && line[at - 1] <= '9') key_ = value_ = std::nullopt;
            *kept = std::string(*text);
            if (!key_ || !value_) continue;
            if (*key_ == "SpAreaId") entry_.plane = number(*value_, 0);
            else if (*key_ == "SpAreaLevel") entry_.timemark = number(*value_, -1);
        }
    }
    return std::nullopt;
}

std::optional<ChartLogin> ChartReader::feed(std::string_view line) {
    constexpr std::size_t kTime = 19;   // "2026.12.26-15.14.52"
    if (!reading_) {
        if (line.starts_with("[20") && line.size() > kTime) {
            login_.time = std::string(line.substr(1, kTime));
            return std::nullopt;
        }
        column_ = line.find(kList);
        if (column_ == std::string_view::npos) return std::nullopt;
        reading_ = true;
        login_.nodes.clear();
    } else if (line.size() <= column_ || line.starts_with('[') || line[column_] == '+' ||
               (line.find("+key [") == std::string_view::npos && line.find("+value [") == std::string_view::npos)) {
        reading_ = false;
        return std::exchange(login_, {});
    }
    if (const auto id = field(line, "+key [")) login_.nodes.push_back(number(*id, 0));
    return std::nullopt;
}

std::vector<ChartLogin> chartLogins(std::string_view log) {
    std::vector<ChartLogin> out;
    const std::boyer_moore_horspool_searcher list(ChartReader::kList.begin(), ChartReader::kList.end());
    for (auto at = log.begin(); (at = std::search(at, log.end(), list)) != log.end();) {
        // From the last line with a time before it.
        const std::size_t timed = log.rfind("\n[20", static_cast<std::size_t>(at - log.begin()));
        std::size_t from = timed == std::string_view::npos ? 0 : timed + 1;
        ChartReader reader;
        std::optional<ChartLogin> login;
        while (!login && from < log.size()) {
            const std::size_t end = std::min(log.find('\n', from), log.size());
            std::string_view line = log.substr(from, end - from);
            if (line.ends_with('\r')) line.remove_suffix(1);
            login = reader.feed(line);
            from = end + 1;
        }
        if (!login) break;   // still being written
        if (!login->time.empty()) out.push_back(std::move(*login));   // else cut off at its start
        at = std::max(at + 1, log.begin() + static_cast<std::ptrdiff_t>(std::min(from, log.size())));
    }
    return out;
}

}  // namespace gamelog
