// The window check's "season" run (TOB_UITEST_SEASON, with TOB_UITEST_FRESH): builds of an older season with data of two
// (SeasonData.h). Nobody has a second season's data yet, so the first start makes one up in its settings folder: "SS15" is a
// copy of data/json with a skill renamed, a legendary gone, two talents changed and every range doubled, and data/json itself is its SS14. Each
// start does one step, which restarts the app, and the last one reports for all.
#include "window_check.h"

#include "LinkHandler.h"
#include "MainWindow.h"
#include "Preferences.h"
#include "tob/Versions.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QTimer>
#include <QToolBar>

#include <stdexcept>

namespace {

using json = nlohmann::json;

const char* kSkill = "Frost Spike";
const char* kSkillNow = "Frost Spike Renewed";
const char* kGone = "Blade-dancer's Fingers";

QByteArray textOf(const QString& path) {
    QFile in(path);
    return in.open(QIODevice::ReadOnly) ? in.readAll() : QByteArray();
}
json read(const QString& path) {
    const QByteArray text = textOf(path);
    if (text.isEmpty()) throw std::runtime_error("cannot read " + path.toStdString());
    return json::parse(text.toStdString());
}
void write(const QString& path, const QByteArray& text) {
    QFile out(path);
    if (!out.open(QIODevice::WriteOnly) || out.write(text) != text.size()) throw std::runtime_error("cannot write " + path.toStdString());
}

// Each range doubled: "(40–50)" becomes "(80–100)".
void doubled(json& in) {
    if (in.is_string()) {
        static const QRegularExpression range(QString::fromUtf8("\\((\\d+)–(\\d+)\\)"));
        const QString text = QString::fromStdString(in.get<std::string>());
        QString out;
        qsizetype from = 0;
        for (auto it = range.globalMatch(text); it.hasNext();) {
            const auto m = it.next();
            out += text.mid(from, m.capturedStart() - from) + QString::fromUtf8("(%1–%2)").arg(2 * m.captured(1).toInt()).arg(2 * m.captured(2).toInt());
            from = m.capturedEnd();
        }
        if (from) in = (out + text.mid(from)).toStdString();
    } else if (in.is_structured()) {
        for (json& part : in) doubled(part);
    }
}

// The made-up data folder: SS15 in json, SS14 as it is in seasons.
void makeSeasons(const QString& from, const QString& root) {
    const QString now = root + "/json", old = root + "/seasons/SS14/json";
    QDir().mkpath(now);
    QDir().mkpath(old);
    for (const QString& file : QDir(from).entryList({"*.json"}, QDir::Files)) {
        QFile::copy(from + "/" + file, now + "/" + file);
        QFile::copy(from + "/" + file, old + "/" + file);
        QFile::setPermissions(now + "/" + file, QFile::ReadOwner | QFile::WriteOwner);
    }
    QByteArray skills = textOf(from + "/skills.json");
    skills.replace("\"SS14Season\"", "\"SS15Season\"");
    skills.replace(QByteArray("\"") + kSkill + "\"", QByteArray("\"") + kSkillNow + "\"");
    write(now + "/skills.json", skills);
    json ids = read(from + "/item_ids.json");
    for (auto it = ids["legendaries"].begin(); it != ids["legendaries"].end();)
        it = it->value("name", "") == kGone ? ids["legendaries"].erase(it) : std::next(it);
    write(now + "/item_ids.json", QByteArray::fromStdString(ids.dump()));
    json boards = read(from + "/talent_boards.json");
    for (json& b : boards) {
        if (b.value("slug", "") != "Ranger") continue;
        json nodes = json::array();
        for (json n : b["nodes"]) {
            if (n["col"] == 4 && n["row"] == 3) continue;   // gone
            if (n["col"] == 0 && n["row"] == 2) n["mods"] = {"+9% Minion Damage"};
            if (n["col"] == 5 && n["row"] == 3) n["max_points"] = 2;
            nodes.push_back(std::move(n));
        }
        b["nodes"] = std::move(nodes);
    }
    write(now + "/talent_boards.json", QByteArray::fromStdString(boards.dump()));
    for (const char* file : {"gear_types.json", "vorax.json", "crafting.json", "legendaries.json", "pactspirits.json", "fates.json"}) {
        json all = read(from + "/" + file);
        if (std::string(file) == "legendaries.json") all.erase(kGone);
        doubled(all);
        write(now + "/" + file, QByteArray::fromStdString(all.dump()));
    }
}

// Dev: TOB_SEASON_SHOT=<folder> saves pictures.
void shot(QWidget& of, const char* name) {
    if (const QString folder = qEnvironmentVariable("TOB_SEASON_SHOT"); !folder.isEmpty()) of.grab().save(QDir(folder).filePath(QString(name) + ".png"));
}

bool g_ticked = false;   // whether the question's tick box was on

// Presses a button of the question the next step asks.
void answer(MainWindow& w, const char* name, QMessageBox::StandardButton with) {
    QTimer::singleShot(0, &w, [name = QString(name), with] {
        for (QWidget* top : QApplication::topLevelWidgets())
            if (auto* box = qobject_cast<QMessageBox*>(top); box && box->isVisible() && box->objectName() == name) g_ticked = box->checkBox() && box->checkBox()->isChecked(), shot(*box, name.toUtf8().constData()), box->button(with)->click();
    });
}

const json* pageOf(const json& build, const char* board) {
    for (const json& p : build["talents"])
        if (p.value("board", "") == board) return &p;
    return nullptr;
}

} // namespace

void checkSeasonStarts(MainWindow& w, const windowcheck::Check& report, QStringList&) {
    QSettings settings;
    const int step = settings.value("seasonCheck/step", 0).toInt();
    QStringList said = settings.value("seasonCheck/said").toStringList();
    const QString folder = prefs::dataFolder(), file = QDir(folder).filePath("Old.json");
    const auto check = [&](bool ok, const QString& what) { said << (ok ? "1" : "0") + what; };
    // What was checked goes to the next start, which `go` brings about.
    const auto next = [&](const std::function<void()>& go) {
        settings.setValue("seasonCheck/step", step + 1);
        settings.setValue("seasonCheck/said", said);
        settings.sync();
        go();
        if (w.isVisible()) report(false, QString("step %1 did not restart the app").arg(step));
    };
    auto* bar = w.findChild<QToolBar*>("seasonBar");
    const auto* text = w.findChild<QLabel*>("seasonText");
    auto* convert = w.findChild<QPushButton*>("seasonConvert");
    auto* game = w.findChild<QAction*>("gameImport");
    auto* box = w.findChild<QPlainTextEdit*>("extraLines");
    if (!bar || !text || !convert || !game || !box) return report(false, "the season bar is there");
    const QString old = "SS14 Build: SS14 data and items. Calculations use SS15 engine";
    const auto main = [&] { return w.build_["skills"].value("main", ""); };
    const auto dialogText = [&] {
        const auto* l = w.findChild<QLabel*>("seasonReportText");
        return l && l->isVisible() ? l->text() : QString();
    };
    if (step == 0) {
        check(w.seasons_.old.empty() && !bar->isVisible(), "with one season's data there is no season bar");
        const QString root = QDir(folder).filePath("data");
        makeSeasons(QDir(w.dataDir_).filePath("json"), root);
        QFile::copy(QDir(w.dataDir_).filePath("builds/Rehan2_FrostSpike.json"), file);
        qputenv("TOB_DATA_DIR", root.toUtf8());
        return next([&] {
            QProcess::startDetached(linkhandler::program(), {});
            w.closingForUpdate_ = true;
            w.close();
        });
    }
    if (step == 1) {
        check(w.season_ == "SS15" && w.seasons_.old == std::vector<std::string>{"SS14"} && !bar->isVisible() && game->isEnabled(), "a new build is of the current season");
        return next([&] { w.loadBuildPath(file); });
    }
    if (step == 2) {
        check(w.season_ == "SS14" && bar->isVisible() && text->text() == old && convert->isVisible() && convert->text() == "Convert to SS15", "an SS14 build opens with SS14's data, and the bar says so: " + text->text());
        check(main() == kSkill && w.data_.skill(kSkill) && !w.data_.skill(kSkillNow) && w.buildPath_ == file && !w.dirty_, "it is the build as it was, with its file");
        check(settings.value("recentBuilds").toStringList().value(0) == file, "and first in Recent");
        check(!game->isEnabled() && !w.readsGameLog(), "nothing is read from the game, which is in the new season");
        shot(w, "bar");
        box->setPlainText("+8% Cast Speed");
        w.commitEdit();
        check(w.saveBuild() && read(file).value("season", "") == "SS14", "Save keeps it an SS14 build");
        box->setPlainText("+9% Cast Speed");
        answer(w, "seasonAsk", QMessageBox::Yes);
        return next([&] {
            convert->click();
            QSettings().setValue("seasonCheck/ticked", g_ticked);
        });
    }
    if (step == 3) {
        const QString said3 = dialogText();
        const json* ranger = pageOf(w.build_, "Ranger");
        json expected = *pageOf(read(file), "Ranger");   // places are [column, row, points]
        json& nodes = expected["nodes"];
        nodes.erase(std::ranges::find(nodes, json{4, 3, 3}));
        *std::ranges::find(nodes, json{5, 3, 3}) = {5, 3, 2};
        const bool points = ranger && (*ranger)["nodes"] == nodes && *pageOf(w.build_, "Druid") == *pageOf(read(file), "Druid") && *pageOf(w.build_, "Lich") == *pageOf(read(file), "Lich");
        check(w.season_ == "SS15" && !bar->isVisible() && main() == kSkillNow && box->toPlainText() == "+9% Cast Speed", "Convert moves the build to SS15, unsaved edits too, under the new names");
        check(points, "only talent points whose place is gone are taken out, and no place has more than it takes");
        check(said3.contains(kGone) && said3.contains("+9% Minion Damage") && said3.contains("is gone: 3 points taken out") && said3.count("Ranger:") == 2 && !said3.contains("Druid:") && said3.contains(QString(kSkill) + " \u2192 " + kSkillNow), "a window lists what is gone, changed and renamed");
        const auto kept = tob::versionBuild(w.versions_, 0);
        check(w.dirty_ && w.buildPath_ == file && w.versions_.size() == 1 && kept && kept->value("season", "") == "SS14" && (*kept)["skills"]["main"] == kSkill, "the SS14 build is kept as a snapshot, and nothing is saved yet");
        check(read(file).value("season", "") == "SS14", "the file is still the SS14 build");
        check(settings.value("seasonCheck/ticked").toBool(), "the question's tick box for the items' numbers is on");
        const auto linesAt = [](const json& build, const char* list, const char* name) {
            for (const json& i : build[list])
                if (i.is_object() && i.value("name", "") == name) return i["lines"];
            return json();
        };
        const json was = read(file);
        if (const QString f = qEnvironmentVariable("TOB_SEASON_SHOT"); !f.isEmpty()) write(f + "/report.html", said3.toUtf8());
        check(linesAt(w.build_, "items", kGone) == linesAt(was, "items", kGone) && said3.contains("Kept their SS14 lines"), "an item that is gone keeps its lines");
        const auto holds = [&](const char* list, const char* name, const char* line) {
            const json lines = linesAt(w.build_, list, name);
            return std::ranges::find(lines, json(line)) != lines.end() && said3.contains(QString::fromUtf8(line).toHtmlEscaped());
        };
        check(holds("items", "Heart of Animitta", "+188 Max Life and Max Energy Shield") && holds("items", "Coldlight Sword", "+16% gear Attack Speed") && holds("hero_memories", "Memory of Discipline", "+80% Critical Strike Damage"),
              "a legendary, a crafted item and a memory have SS15's numbers, each listed");
        if (auto* dialog = w.findChild<QDialog*>("seasonReport")) shot(*dialog, "report"), dialog->accept();
        QApplication::processEvents();
        const json before = w.build_;
        check(w.continueFromVersion(0) && main() == kSkillNow && dialogText().contains(kGone), "continuing from the SS14 snapshot converts it the same way");
        check(w.build_["items"] == before["items"] && w.build_["hero_memories"] == before["hero_memories"] && w.build_["pactspirits"] == before["pactspirits"], "with the same new numbers");
        w.undoRedo(false);
        check(w.build_ == before, "as one Undo step");
        for (auto* d : w.findChildren<QDialog*>("seasonReport")) delete d;   // the one before
        prefs::setConvertItems(false);
        check(w.continueFromVersion(0) && w.build_["items"] == was["items"] && w.build_["hero_memories"] == was["hero_memories"] && dialogText().contains("keep the lines they had in SS14"), "without the tick box every item keeps its lines");
        w.undoRedo(false);
        prefs::setConvertItems(true);
        check(w.saveBuild() && read(file).value("season", "") == "SS15", "Save makes it an SS15 build");
        answer(w, "seasonSnapshot", QMessageBox::Open);
        return next([&] { w.viewVersion(0); });
    }
    if (step == 4) {
        check(w.season_ == "SS14" && bar->isVisible() && main() == kSkill && w.dirty_ && w.buildPath_.isEmpty(), "viewing the SS14 snapshot opens it as a build of its own, with SS14's data");
        w.setDirty(false);
        return next([&] { w.newBuild(); });
    }
    check(w.season_ == "SS15" && !bar->isVisible() && main().empty() && !w.dirty_, "New goes back to the current season");
    json future = w.build_;
    future["season"] = "SS99";
    w.setBuild(future);
    check(bar->isVisible() && text->text().contains("SS99") && !convert->isVisible(), "a build of a season this version lacks says the app needs an update");
    for (const QString& line : said) report(line.startsWith('1'), line.mid(1));
}

void windowcheck::season(MainWindow& w, const Check& check, QStringList& lines) {
    try {
        checkSeasonStarts(w, check, lines);
    } catch (const std::exception& e) {
        check(false, QString("stopped in step %1: ").arg(QSettings().value("seasonCheck/step", 0).toInt()) + e.what());
    }
}
