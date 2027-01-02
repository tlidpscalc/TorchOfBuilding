// The window's part of seasons (SeasonData.h): which season's data it starts with, the restart into another build's, the bar
// that says so, and Convert.
#include "MainWindow.h"

#include "CheckColour.h"
#include "Lang.h"
#include "LinkHandler.h"
#include "Preferences.h"
#include "tob/Upgrades.h"
#include "tob/Versions.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QCoreApplication>
#include <QDate>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QScrollArea>
#include <QToolBar>
#include <QVBoxLayout>

#include <cmath>
#include <future>
#include <optional>

CraftData readCraftData(const QDir& json);   // MainWindow.cpp

namespace {

QString qs(const std::string& s) { return QString::fromStdString(s); }

nlohmann::json jsonIn(const QString& path) {
    QFile in(path);
    return in.open(QIODevice::ReadOnly) ? nlohmann::json::parse(in.readAll().toStdString(), nullptr, false) : nlohmann::json();
}

// What a kind of name (NameIds.h) is called over its list.
QString kindTitle(const std::string& kind) {
    if (kind == "skills") return MainWindow::tr("Skills and supports");
    if (kind == "trees") return MainWindow::tr("Heroes");
    if (kind == "traits") return MainWindow::tr("Hero traits");
    if (kind == "boards") return MainWindow::tr("Talent boards");
    if (kind == "cores") return MainWindow::tr("Core talents");
    if (kind == "pactspirits") return MainWindow::tr("Pactspirits");
    if (kind == "fates") return MainWindow::tr("Fates");
    if (kind == "legendaries") return MainWindow::tr("Legendary gear");
    return MainWindow::tr("Gear bases");
}

QString shownName(const std::string& kind, const std::string& name) {
    return (kind == "skills" ? lang::skill(qs(name)) : lang::name(qs(name).replace('_', ' '))).toHtmlEscaped();
}

QString shownLines(const std::string& lines) { return lang::text(qs(lines)).toHtmlEscaped().replace('\n', ", "); }

QString itemKind(const std::string& kind) {
    if (kind == "gear") return MainWindow::tr("Gear");
    if (kind == "memories") return MainWindow::tr("Hero Memories");
    if (kind == "slates") return MainWindow::tr("Slates");
    if (kind == "pactspirits") return MainWindow::tr("Pactspirits");
    if (kind == "supports") return MainWindow::tr("Supports");
    return MainWindow::tr("Prisms");
}

QString itemName(const std::string& kind, const std::string& name) { return shownName(kind == "supports" ? "skills" : kind, name); }

// Each thing with new numbers, its changed lines beside what they were, then what kept its lines.
QString itemsHtml(const itemseason::Changes& c, const QString& from, const QString& to) {
    QString html, kind;
    const auto line = [](const std::string& l) { return lang::line(qs(l)).toHtmlEscaped(); };
    if (c.changed.empty()) html += "<p>" + MainWindow::tr("No numbers on gear, memories, slates or Pactspirits changed.") + "</p>";
    else html += "<h3>" + MainWindow::tr("New numbers") + "</h3><p>" + MainWindow::tr("Each roll keeps its place in its range. In the game only new drops get these numbers.") + "</p>";
    for (const auto& i : c.changed) {
        if (const QString k = itemKind(i.kind); k != kind) html += "<h4>" + (kind = k) + "</h4>";
        html += "<p><b>" + itemName(i.kind, i.name) + "</b>";
        const bool pairs = i.removed.size() == i.added.size();
        for (std::size_t n = 0; pairs && n < i.added.size(); ++n) html += "<br>" + line(i.removed[n]) + " \u2192 " + line(i.added[n]);
        if (!pairs) {
            for (const auto& l : i.removed) html += "<br>" + MainWindow::tr("Gone: %1").arg(line(l));
            for (const auto& l : i.added) html += "<br>" + MainWindow::tr("New: %1").arg(line(l));
        }
        html += "</p>";
    }
    if (c.kept.empty()) return html;
    html += "<h3>" + MainWindow::tr("Kept their %1 lines").arg(from) + "</h3><p>" + MainWindow::tr("They have a line %1 does not have, or one typed by hand. Edit one to give it %1's numbers.").arg(to) + "</p>";
    kind.clear();
    for (const auto& [k, name] : c.kept) {
        if (const QString title = itemKind(k); title != kind) html += (kind.isEmpty() ? "<p><b>" : "</p><p><b>") + (kind = title) + ":</b> ";
        else html += ", ";
        html += itemName(k, name);
    }
    return html + "</p>";
}

// What the player should look at after a build moved to another season.
QString conversionHtml(const seasondata::Conversion& c, const std::optional<itemseason::Changes>& items, const QString& from, const QString& to) {
    QString html;
    if (c.gone.empty() && c.talents.empty()) html += "<p>" + MainWindow::tr("Everything this build uses is still in %1.").arg(to) + "</p>";
    if (!c.gone.empty()) html += "<h3>" + MainWindow::tr("Not in %1 any more").arg(to) + "</h3><p>" + MainWindow::tr("They are still in the build, but do nothing until you replace them.") + "</p>";
    std::string kind;
    for (const auto& [k, name] : c.gone) {
        if (k != kind) html += (kind.empty() ? "<p>" : "</p><p>") + QString("<b>%1:</b> ").arg(kindTitle(k)) + shownName(k, name);
        else html += ", " + shownName(k, name);
        kind = k;
    }
    if (!kind.empty()) html += "</p>";
    if (!c.talents.empty()) {
        html += "<h3>" + MainWindow::tr("Talents that changed") + "</h3><p>" + MainWindow::tr("Points stay at their place on the board, and these places give something else now.") + "</p><ul>";
        for (const auto& t : c.talents) {
            const QString was = t.was.empty() ? MainWindow::tr("nothing") : shownLines(t.was);
            html += "<li><b>" + lang::name(qs(t.board)).toHtmlEscaped() + ":</b> " +
                    (t.now.empty() ? MainWindow::tr("%1 is gone: %2 points taken out").arg(was).arg(t.points)
                                   : MainWindow::tr("%1 is now %2").arg(was, shownLines(t.now))) + "</li>";
        }
        html += "</ul>";
    }
    if (!c.renamed.empty()) {
        html += "<h3>" + MainWindow::tr("Renamed") + "</h3><ul>";
        for (const auto& [was, now] : c.renamed) html += "<li>" + qs(was).toHtmlEscaped() + " \u2192 " + lang::text(qs(now)).toHtmlEscaped() + "</li>";
        html += "</ul>";
    }
    if (items) return html + itemsHtml(*items, from, to);
    return html + "<p>" + MainWindow::tr("Gear, memories, slates and Pactspirits keep the lines they had in %1. Edit one to give it %2's numbers.").arg(from, to) + "</p>";
}

} // namespace

// Before the data is read: the season of the build the window is about to open. The one a restart left comes first.
void MainWindow::pickSeason() {
    seasons_ = seasondata::find();
    season_ = seasons_.current;
    if (!seasons_.old.empty()) {
        const nlohmann::json resume = jsonIn(resumePath());
        nlohmann::json build;
        if (resume.is_object() && resume.contains("build") && resume["build"].is_object()) build = resume["build"];
        else if (const QString path = startBuildPath(); !path.isEmpty()) build = jsonIn(path);
        if (build.is_object()) season_ = seasons_.openIn(seasondata::of(build));
        if (resume.is_object() && resume.contains("season") && resume["season"].is_string()) season_ = seasons_.openIn(resume["season"].get<std::string>());
    }
    dataDir_ = seasons_.folder(season_);
}

// Over the tabs, under the snapshot's bar, while the build's season is not the current one.
void MainWindow::addSeasonBar() {
    addToolBarBreak();
    seasonBar_ = addToolBar(tr("Season"));
    seasonBar_->setObjectName("seasonBar");
    seasonBar_->setMovable(false);
    seasonBar_->toggleViewAction()->setVisible(false);
    auto* box = new QFrame;
    box->setObjectName("seasonBanner");
    auto* row = new QHBoxLayout(box);
    row->setContentsMargins(10, 4, 6, 4);
    row->setSpacing(10);
    seasonText_ = new QLabel;
    seasonText_->setObjectName("seasonText");
    row->addWidget(seasonText_, 1);
    auto* button = new QPushButton(tr("Convert to %1").arg(qs(seasons_.current)));
    button->setObjectName("seasonConvert");
    button->setToolTip(tr("Moves this build to the current season's data. The build as it is now is kept as a snapshot."));
    connect(button, &QPushButton::clicked, this, [this] { convertSeason(); });
    row->addWidget(button);
    const auto style = [box] {
        box->setStyleSheet(QString("#seasonBanner { background: %1; border: 1px solid %2; border-radius: %3px; } #seasonBanner QLabel { color: %4; background: transparent; }")
                               .arg(checkcolour::kBannerBackground, checkcolour::name()).arg(theme::radius()).arg(checkcolour::kBannerText));
    };
    theme::onChange(box, style);
    style();
    seasonBar_->addWidget(box);
    seasonBar_->hide();
}

// `build` as it opened, its season still in it.
void MainWindow::showSeasonBar(const nlohmann::json& build) {
    if (!seasonBar_) return;
    const std::string own = seasondata::of(build);
    const bool newer = seasondata::number(own) > seasondata::number(seasons_.current), old = season_ != seasons_.current;
    if (newer) seasonText_->setText(tr("This build is from %1, which this version of TorchOfBuilding does not have yet. Update the app to open it with %1's data.").arg(qs(own)));
    else seasonText_->setText(tr("%1 Build: %1 data and items. Calculations use %2 engine").arg(qs(season_), qs(seasons_.current)));
    findChild<QPushButton*>("seasonConvert")->setVisible(!newer);
    seasonBar_->setVisible(newer || old);
}

// A build about to open that is of another season than the running one: the app starts again there with it, and nothing more is
// done here. False when it opens here. The build on screen was asked about before (confirmDiscard).
bool MainWindow::opensInItsSeason(const nlohmann::json& build, const QString& path, bool unsaved, const QString& said) {
    const std::string season = seasons_.openIn(seasondata::of(build));
    if (!loaded_ || season == season_) return false;   // not loaded: the start, whose season was picked for its build
    startAgainWith({{"build", build}, {"path", path.toStdString()}, {"dirty", unsaved}, {"from", TOB_VERSION}, {"season", season}, {"said", said.toStdString()}});
    return true;
}

bool MainWindow::startAgainWith(const nlohmann::json& resume) {
    if (closeWith(resume)) return QProcess::startDetached(linkhandler::program(), {});
    QMessageBox::warning(this, tr("Open build"), tr("TorchOfBuilding has to restart to use that season's data, and could not. Your build is still open here."));
    return false;
}

// The build moves to the current season: kept as it is in a snapshot, then opened there, where resumeAfterUpdate converts it.
void MainWindow::convertSeason() {
    if (season_ == seasons_.current || !leaveVersion()) return;
    const QString from = qs(season_), to = qs(seasons_.current);
    QMessageBox box(QMessageBox::Question, tr("Convert to %1").arg(to),
                    tr("This moves the build to %2's skills, talents and items, and shows what needs a look. TorchOfBuilding restarts for it.\n\n"
                       "Your %1 build is kept as a snapshot, and nothing is saved until you save.").arg(from, to), QMessageBox::Yes | QMessageBox::Cancel, this);
    box.setObjectName("seasonAsk");
    box.button(QMessageBox::Yes)->setText(tr("Convert"));
    auto* items = new QCheckBox(tr("Give gear, memories, slates and Pactspirits %1's numbers").arg(to));
    items->setObjectName("seasonItems");
    items->setChecked(prefs::convertItems());
    items->setToolTip(tr("Shows the build as it would be with new drops. In the game, items you already have keep their %1 numbers.").arg(from));
    box.setCheckBox(items);
    if (box.exec() != QMessageBox::Yes) return;
    prefs::setConvertItems(items->isChecked());
    commitEdit();
    ensureResults();
    nlohmann::json resume = resumeNow();
    tob::VersionInfo info{.name = tr("%1 build").arg(from).toStdString(), .note = tr("As it was before it moved to %1").arg(to).toStdString(),
                          .date = QDate::currentDate().toString(Qt::ISODate).toStdString(), .level = build_.value("character_level", 0), .dps = {}};
    if (const double dps = tobDps(build_); std::isfinite(dps) && dps > 0) info.dps = dps;
    const nlohmann::json now = names().withIds(build_);
    resume["build"] = tob::withVersions(now, tob::addVersion(versions_, now, info));
    resume["dirty"] = true;
    resume["season"] = seasons_.current;
    resume["convert"] = true;
    resume["items"] = items->isChecked();
    startAgainWith(resume);
}

MainWindow::Converted MainWindow::convertHere(nlohmann::json& build, bool items) {
    Converted out{.from = seasondata::of(build), .build = {}, .items = {}};
    const QString folder = seasons_.folder(seasons_.openIn(out.from));
    const nlohmann::json before = build;
    out.build = seasondata::convert(build, names(), jsonIn(QDir(folder).filePath("json/talent_boards.json")), data_.boards);
    if (!items) return out;
    QApplication::setOverrideCursor(Qt::WaitCursor);   // about a second: the older season's tables, then each item
    auto game = std::async(std::launch::async, [dir = std::filesystem::path(folder.toStdWString())] { return tob::GameData::load(dir); });
    const CraftData craft = readCraftData(QDir(QDir(folder).filePath("json")));
    const tob::GameData old = game.get();
    out.items = itemseason::convert(build, before, {craft, old.skills}, {craftData_, data_.skills});
    QApplication::restoreOverrideCursor();
    return out;
}

void MainWindow::showConversion(const Converted& c) {
    auto* dialog = new QDialog(this);
    dialog->setObjectName("seasonReport");
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Converted to %1").arg(qs(season_)));
    auto* layout = new QVBoxLayout(dialog);
    auto* text = new QLabel(conversionHtml(c.build, c.items, qs(c.from), qs(season_)));
    text->setObjectName("seasonReportText");
    text->setTextFormat(Qt::RichText);
    text->setWordWrap(true);
    text->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    text->setTextInteractionFlags(Qt::TextSelectableByMouse);
    text->setContentsMargins(6, 0, 10, 0);
    auto* area = new QScrollArea;
    area->setWidget(text);
    area->setWidgetResizable(true);
    area->setFrameShape(QFrame::NoFrame);
    layout->addWidget(area, 1);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok);
    connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    layout->addWidget(buttons);
    dialog->resize(620, c.build.gone.empty() && c.build.talents.empty() && (!c.items || (c.items->changed.empty() && c.items->kept.empty())) ? 260 : 560);
    dialog->open();
}

// A snapshot of another season than the one on screen: looked at as a build of its own, in its season. False when it is of
// this one.
bool MainWindow::viewsInItsSeason(const nlohmann::json& build, const QString& name) {
    const std::string season = seasons_.openIn(seasondata::of(build));
    if (season == season_) return false;
    QMessageBox box(QMessageBox::Question, tr("Snapshot from %1").arg(qs(season)),
                    tr("\"%1\" is from %2, so it opens as a build of its own, with %2's data. TorchOfBuilding restarts for it.").arg(name, qs(season)),
                    QMessageBox::Open | QMessageBox::Cancel, this);
    box.setObjectName("seasonSnapshot");
    box.setTextFormat(Qt::PlainText);   // the name may be another player's
    if (box.exec() == QMessageBox::Open && confirmDiscard()) opensInItsSeason(build, {}, true, {});
    return true;
}
