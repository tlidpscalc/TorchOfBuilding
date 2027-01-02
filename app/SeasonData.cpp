#include "SeasonData.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <algorithm>
#include <cctype>
#include <cstdlib>

namespace seasondata {

namespace {

using json = nlohmann::json;

// A member, or null: builds come from other players and tools.
const json& member(const json& j, const char* key) {
    static const json none;
    if (!j.is_object()) return none;
    const auto it = j.find(key);
    return it == j.end() ? none : *it;
}

const json* boardOf(const json& boards, const std::string& slug) {
    if (boards.is_array() && !slug.empty())
        for (const json& b : boards)
            if (member(b, "slug") == slug) return &b;
    return nullptr;
}

const json* nodeAt(const json& board, int col, int row) {
    for (const json& n : member(board, "nodes"))
        if (member(n, "row") == row && member(n, "col") == col) return &n;
    return nullptr;
}

std::string described(const json& node) {
    std::string out;
    for (const json& m : member(node, "mods"))
        if (m.is_string()) out += (out.empty() ? "" : "\n") + m.get<std::string>();
    if (out.empty() && member(node, "name").is_string()) out = member(node, "name").get<std::string>();
    return out;
}

std::string withoutNumbers(const std::string& text) {
    std::string out;
    for (const char c : text)
        if (!std::isdigit(static_cast<unsigned char>(c)) && c != '.') out += c;
    return out;
}

void convertPage(json& page, const json& oldPage, const json& oldBoards, const json& newBoards, std::vector<Conversion::Talent>& out) {
    const json &slug = member(page, "board"), &oldSlug = member(oldPage, "board");
    if (!slug.is_string() || !oldSlug.is_string() || !member(page, "nodes").is_array()) return;
    const json* before = boardOf(oldBoards, oldSlug.get<std::string>());
    const json* now = boardOf(newBoards, slug.get<std::string>());
    if (!before || !now) return;   // a board with no tree, or one that is gone (listed by its name)
    json kept = json::array();
    for (const json& place : page["nodes"]) {
        if (!place.is_array() || place.size() < 3 || !std::ranges::all_of(place, [](const json& n) { return n.is_number_integer(); })) {
            kept.push_back(place);
            continue;
        }
        const int col = place[0], row = place[1], points = place[2];
        const json *was = nodeAt(*before, col, row), *is = nodeAt(*now, col, row);
        if (!was && !is) {   // on no board: not this season's doing
            kept.push_back(place);
            continue;
        }
        const std::string wasText = was ? described(*was) : std::string(), isText = is ? described(*is) : std::string();
        if (!is || withoutNumbers(wasText) != withoutNumbers(isText)) out.push_back({member(*now, "name").is_string() ? member(*now, "name").get<std::string>() : slug.get<std::string>(), points, wasText, isText});
        if (!is) continue;
        json next = place;
        if (const json& most = member(*is, "max_points"); most.is_number_integer()) next[2] = std::min(points, most.get<int>());
        kept.push_back(std::move(next));
    }
    page["nodes"] = std::move(kept);
}

void convertTalents(json& parts, const json& oldParts, const json& oldBoards, const json& newBoards, std::vector<Conversion::Talent>& out) {
    if (!member(parts, "talents").is_array()) return;
    const json& oldPages = member(oldParts, "talents");
    for (std::size_t i = 0; i < parts["talents"].size() && i < oldPages.size(); ++i) convertPage(parts["talents"][i], oldPages[i], oldBoards, newBoards, out);
}

} // namespace

std::string of(const nlohmann::json& build) {
    const json& season = member(build, "season");
    return season.is_string() && number(season.get<std::string>()) > 0 ? season.get<std::string>() : kFirst;
}

int number(const std::string& season) {
    const bool named = season.size() > 2 && season.size() < 6 && season.starts_with("SS") &&
                       std::all_of(season.begin() + 2, season.end(), [](unsigned char c) { return std::isdigit(c); });
    return named ? std::atoi(season.c_str() + 2) : 0;
}

std::string newestIn(const QByteArray& skillsJson) {
    static const QByteArray kField = "\"season\": \"SS";
    int newest = 0;
    for (qsizetype at = 0; (at = skillsJson.indexOf(kField, at)) >= 0;) {
        at += kField.size();
        int n = 0;
        while (at < skillsJson.size() && std::isdigit(static_cast<unsigned char>(skillsJson[at])) && n < 1000) n = n * 10 + (skillsJson[at++] - '0');
        newest = std::max(newest, n);
    }
    return newest ? "SS" + std::to_string(newest) : std::string();
}

QString Seasons::folder(const std::string& season) const {
    return season == current || root.isEmpty() ? root : QDir(root).filePath("seasons/" + QString::fromStdString(season));
}

std::string Seasons::openIn(const std::string& season) const {
    std::string best = current;
    for (const std::string& s : old)   // newest first, so the last that still fits is the nearest
        if (number(s) >= number(season)) best = s;
    return best;
}

Seasons find() {
    const auto holds = [](const QString& folder) { return QFileInfo::exists(QDir(folder).filePath("json/skills.json")); };
    Seasons out;
    if (const QString named = qEnvironmentVariable("TOB_DATA_DIR"); !named.isEmpty() && holds(named)) out.root = named;
    for (const QString& start : {QCoreApplication::applicationDirPath(), QDir::currentPath()}) {
        QDir dir(start);
        for (int i = 0; out.root.isEmpty() && i < 8; ++i) {
            if (holds(dir.filePath("data"))) out.root = dir.filePath("data");
            if (!dir.cdUp()) break;
        }
    }
    if (out.root.isEmpty()) return out;
    if (QFile skills(QDir(out.root).filePath("json/skills.json")); skills.open(QIODevice::ReadOnly)) out.current = newestIn(skills.readAll());
    if (out.current.empty()) out.current = kFirst;
    for (const QString& name : QDir(QDir(out.root).filePath("seasons")).entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        const std::string season = name.toStdString();
        if (number(season) > 0 && number(season) < number(out.current) && holds(out.folder(season))) out.old.push_back(season);
    }
    std::ranges::sort(out.old, [](const std::string& a, const std::string& b) { return number(a) > number(b); });
    return out;
}

Conversion convert(nlohmann::json& build, const nameids::Names& names, const nlohmann::json& oldBoards, const nlohmann::json& newBoards) {
    Conversion out;
    if (!build.is_object()) return out;
    const json before = build;
    out.renamed = names.update(build);
    for (const auto& [kind, left] : nameids::readTable(member(build, "name_ids")))   // ids no name has now
        for (const auto& [name, id] : left) out.gone.emplace_back(kind, name);
    convertTalents(build, before, oldBoards, newBoards, out.talents);
    const json& loadouts = member(member(before, "loadouts"), "list");
    for (std::size_t i = 0; loadouts.is_array() && i < loadouts.size(); ++i)
        if (member(loadouts[i], "parts").is_object())
            convertTalents(build["loadouts"]["list"][i]["parts"], loadouts[i]["parts"], oldBoards, newBoards, out.talents);
    return out;
}

} // namespace seasondata
