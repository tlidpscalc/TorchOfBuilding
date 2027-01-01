#include "BuildLinks.h"
#include "Theme.h"
#include "Wording.h"

#include "ShareCode.h"
#include "tob/Versions.h"

#include <QCheckBox>
#include <QCoreApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QUrl>
#include <QVBoxLayout>

#include <nlohmann/json.hpp>

#ifndef TOB_VERSION
#define TOB_VERSION "dev"
#endif
#ifndef TOB_BUILDLINK_URL
#define TOB_BUILDLINK_URL ""
#endif

namespace buildlinks {

namespace {

// A share code is at most 256K characters (ShareCode.cpp); a reply past this is not one, so the download stops.
constexpr qint64 kMaxReplyBytes = 300 * 1024;
constexpr qint64 kMaxPriceBytes = 4 * 1024 * 1024;   // the whole price list: 48 KB on 2026-12-25
constexpr const char* kPrivacyUrl = "https://github.com/tlidpscalc/TorchOfBuilding/blob/main/PRIVACY.md";

QNetworkAccessManager& network() {
    static QNetworkAccessManager* manager = new QNetworkAccessManager;   // lives as long as the app
    return *manager;
}

QNetworkRequest request(const QString& path) {
    QNetworkRequest r(QUrl(base() + path));
    r.setHeader(QNetworkRequest::UserAgentHeader, QString("TorchOfBuilding/" TOB_VERSION));
    r.setTransferTimeout(20'000);
    return r;
}

// One finished reply: its body, or why it failed ("reason" from TLI Companion's JSON errors when it gave one).
void finish(QNetworkReply* reply, QObject* context,
            std::function<void(bool ok, const QByteArray& body, const QString& error)> done, qint64 most = kMaxReplyBytes) {
    QObject::connect(reply, &QNetworkReply::downloadProgress, reply, [reply, most](qint64 got, qint64) {
        if (got > most) reply->abort();
    });
    QPointer<QObject> alive(context);
    QObject::connect(reply, &QNetworkReply::finished, reply, [reply, alive, most, done = std::move(done)] {
        reply->deleteLater();
        if (!alive) return;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray body = reply->bytesAvailable() <= most ? reply->readAll() : QByteArray();
        if (reply->error() == QNetworkReply::NoError && status >= 200 && status < 300) return done(true, body, {});
        const nlohmann::json json = nlohmann::json::parse(body.toStdString(), nullptr, false);
        QString error = status == 404   ? QCoreApplication::translate("BuildLinks", "There is no build at that link (removed by its author, or a wrong id)")
                        : status == 429 ? QCoreApplication::translate("BuildLinks", "Too many requests to TLI Companion; try again in a minute")
                                        : reply->errorString();
        if (status != 404 && status != 429 && json.is_object() && json.contains("error") && json["error"].is_string()) {
            error = QString::fromStdString(json["error"].get<std::string>());
            if (json.contains("reason") && json["reason"].is_string())
                error += " (" + QString::fromStdString(json["reason"].get<std::string>()) + ")";
        }
        if (status) error += QString(" [HTTP %1]").arg(status);
        done(false, {}, wording::capital(error));
    });
}

QString text(const nlohmann::json& j, const char* key) {
    return j.contains(key) && j[key].is_string() ? QString::fromStdString(j[key].get<std::string>()) : QString();
}

// The link's suggested title (TLI Companion keeps up to 80 characters): the build's file name, without its folder or
// ".json"; "Hero: main skill" for a build not saved yet.
QString suggestedTitle(const nlohmann::json& build, const QString& path) {
    if (const QString name = QFileInfo(path).completeBaseName().trimmed(); !name.isEmpty()) return name.left(80);
    QString hero = text(build, "hero").section('|', -1).trimmed();
    if (hero == "Pin") hero = "Bing";   // tlidb names Bing "Pin"
    const QString skill = build.contains("skills") && build["skills"].is_object() ? text(build["skills"], "main") : QString();
    return (hero.isEmpty() || skill.isEmpty() ? hero + skill : hero + ": " + skill).left(80);
}

} // namespace

QString base() {
    QString url = qEnvironmentVariable("TOB_BUILDLINK_URL");
    if (url.isEmpty()) url = QString::fromUtf8(TOB_BUILDLINK_URL);
    while (url.endsWith('/')) url.chop(1);
    return url;
}

bool enabled() { return !base().isEmpty(); }

QString linkId(const QString& text) {
    static const QRegularExpression id(R"((?:^|/b/)([A-Za-z0-9]{8})(?:\.tob1)?/?(?:[?#].*)?$)");
    const auto m = id.match(text.trimmed());
    return m.hasMatch() ? m.captured(1) : QString();
}

void fetchCode(QObject* context, const QString& id, std::function<void(bool ok, const QString& codeOrError)> done) {
    finish(network().get(request("/b/" + id + ".tob1")), context,
           [done = std::move(done)](bool ok, const QByteArray& body, const QString& error) {
               done(ok, ok ? QString::fromUtf8(body).trimmed() : error);
           });
}

QString deleteKey(const QString& id) { return QSettings().value("buildLinks/" + id).toString(); }

void createLink(QObject* context, const QString& code, const QString& title, const QString& author,
                std::function<void(bool ok, const Created& link, const QString& error)> done) {
    nlohmann::json body = {{"code", code.toStdString()}};
    if (!title.trimmed().isEmpty()) body["title"] = title.trimmed().left(80).toStdString();
    if (!author.trimmed().isEmpty()) body["author"] = author.trimmed().left(40).toStdString();
    QNetworkRequest r = request("/api/public/v1/builds");
    r.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    finish(network().post(r, QByteArray::fromStdString(body.dump())), context,
           [done = std::move(done)](bool ok, const QByteArray& bytes, const QString& error) {
               const nlohmann::json reply = nlohmann::json::parse(bytes.toStdString(), nullptr, false);
               Created link{text(reply, "id"), text(reply, "url"), text(reply, "deleteKey"),
                            reply.is_object() && reply.value("created", false)};
               if (ok && (link.id.isEmpty() || link.url.isEmpty())) return done(false, {}, QCoreApplication::translate("BuildLinks", "TLI Companion's reply had no link"));
               if (ok && !link.deleteKey.isEmpty()) QSettings().setValue("buildLinks/" + link.id, link.deleteKey);
               done(ok, link, error);
           });
}

QUrl publishPage(const QString& id) {
    const QString key = deleteKey(id);
    if (key.isEmpty()) return {};
    return QUrl(base() + "/b/" + id + "#key=" + QString::fromLatin1(QUrl::toPercentEncoding(key)) + "&publish=1");
}

void removeLink(QObject* context, const QString& id, std::function<void(bool ok, const QString& error)> done) {
    QNetworkRequest r = request("/api/public/v1/builds/" + id);
    r.setRawHeader("X-Delete-Key", deleteKey(id).toUtf8());
    finish(network().deleteResource(r), context, [id, done = std::move(done)](bool ok, const QByteArray&, const QString& error) {
        if (ok) QSettings().remove("buildLinks/" + id);
        done(ok, error);
    });
}

void fetchPrices(QObject* context, std::function<void(bool ok, const std::map<int, double>& prices, const QString& error)> done) {
    finish(network().get(request("/api/public/v1/prices")), context,
           [done = std::move(done)](bool ok, const QByteArray& body, const QString& error) {
               std::map<int, double> prices;
               if (!ok) return done(false, prices, error.contains("[HTTP 404]") ? QCoreApplication::translate("UpgradesPage", "TLI Companion has no prices now") : error);
               const nlohmann::json reply = nlohmann::json::parse(body.toStdString(), nullptr, false);
               if (reply.is_object() && reply.value("currency", nlohmann::json()) == "FE" && reply.contains("items") && reply["items"].is_array())
                   for (const auto& item : reply["items"]) {
                       if (!item.is_object() || !item.contains("id") || !item.contains("price")) continue;
                       const auto &id = item["id"], &price = item["price"];
                       if (id.is_number_integer() && price.is_number() && price.get<double>() > 0.0) prices[id.get<int>()] = price.get<double>();
                   }
               done(!prices.empty(), prices, prices.empty() ? QCoreApplication::translate("UpgradesPage", "TLI Companion's reply had no prices") : QString());
           }, kMaxPriceBytes);
}

std::optional<nlohmann::json> importDialog(QWidget* parent) {
    QDialog dialog(parent);
    dialog.setObjectName("importCodeDialog");
    dialog.setWindowTitle(QCoreApplication::translate("BuildLinks", "Import share code or link"));
    auto* layout = new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel(enabled() ? QCoreApplication::translate("BuildLinks", "Paste a share code (it starts with TOB1:) or a TLI Companion build link "
                                             "(tlicompanion.com/b/...)")
                                           : QCoreApplication::translate("BuildLinks", "Paste a share code (it starts with TOB1:)")));
    auto* box = new QPlainTextEdit;
    box->setObjectName("importCodeText");
    const QString clip = QGuiApplication::clipboard()->text().trimmed();
    if (clip.startsWith("TOB1:") || (enabled() && !linkId(clip).isEmpty())) box->setPlainText(clip);
    layout->addWidget(box);
    auto* status = new QLabel;
    status->setObjectName("importCodeStatus");
    status->setWordWrap(true);
    layout->addWidget(status);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    QPushButton* ok = buttons->button(QDialogButtonBox::Ok);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    std::optional<nlohmann::json> result;
    auto fail = [status, ok](const QString& why) {
        status->setText("<span style='color:" + theme::css(theme::current().error) + "'>" + why.toHtmlEscaped() + "</span>");
        ok->setEnabled(true);
    };
    QObject::connect(ok, &QPushButton::clicked, &dialog, [&, fail] {
        const QString pasted = box->toPlainText();
        if ((result = sharecode::decode(pasted))) return dialog.accept();
        const QString id = enabled() ? linkId(pasted) : QString();
        if (id.isEmpty()) return fail(enabled() ? QCoreApplication::translate("BuildLinks", "That is not a TorchOfBuilding share code or build link.")
                                                   : QCoreApplication::translate("BuildLinks", "That is not a TorchOfBuilding share code."));
        ok->setEnabled(false);
        status->setText(QCoreApplication::translate("BuildLinks", "Fetching the build from TLI Companion..."));
        fetchCode(&dialog, id, [&, fail](bool fetched, const QString& codeOrError) {
            if (!fetched) return fail(QCoreApplication::translate("BuildLinks", "Could not open the link: %1").arg(codeOrError));
            if ((result = sharecode::decode(codeOrError))) return dialog.accept();
            fail(QCoreApplication::translate("BuildLinks", "The link did not hold a TorchOfBuilding build this version can read."));
        });
    });
    dialog.resize(560, 280);
    return dialog.exec() == QDialog::Accepted ? result : std::nullopt;
}

void shareDialog(QWidget* parent, const nlohmann::json& build, const nlohmann::json& versions, const QString& path) {
    // The codes are made now: the player may keep editing while the link is made.
    const QString alone = sharecode::encode(build), whole = versions.empty() ? alone : sharecode::encode(tob::withVersions(build, versions));
    QDialog dialog(parent);
    dialog.setObjectName("shareLinkDialog");
    dialog.setWindowTitle(QCoreApplication::translate("BuildLinks", "Share as link"));
    auto* layout = new QVBoxLayout(&dialog);
    auto* intro = new QLabel(
        QCoreApplication::translate("BuildLinks", "<p>This uploads the build to <b>TLI Companion</b> (tlicompanion.com), a site run by another developer, and "
        "gives you a short link to post. <b>Anyone with the link can see the build</b>, on TLI Companion's viewer and in "
        "any tool that imports links.</p>"
        "<p>The whole build file is uploaded, as in a share code (with your Config, notes and dummy runs, if any), plus "
        "the title and name below. Nothing else, and no API key or install id. "
        "<a href='%1'>Privacy</a></p>").arg(kPrivacyUrl));
    intro->setWordWrap(true);
    intro->setOpenExternalLinks(true);
    layout->addWidget(intro);
    auto* form = new QFormLayout;
    auto* title = new QLineEdit(suggestedTitle(build, path));
    title->setObjectName("shareLinkTitle");
    title->setMaxLength(80);
    auto* author = new QLineEdit;
    author->setObjectName("shareLinkAuthor");
    author->setMaxLength(40);
    author->setPlaceholderText(QCoreApplication::translate("BuildLinks", "Optional, shown with the build"));
    form->addRow(QCoreApplication::translate("BuildLinks", "Title"), title);
    form->addRow(QCoreApplication::translate("BuildLinks", "Your name"), author);
    layout->addLayout(form);
    auto* history = new QCheckBox(QCoreApplication::translate("BuildLinks", "With its snapshots (%1)").arg(versions.size()));
    history->setObjectName("shareLinkVersions");
    history->setVisible(!versions.empty());
    history->setEnabled(sharecode::fits(whole));   // else too long for the app to read back
    history->setChecked(history->isEnabled() && !versions.empty());
    layout->addWidget(history);
    // Off each time the window opens: a public build is the player's choice for this one build, never remembered.
    auto* publish = new QCheckBox(QCoreApplication::translate("BuildLinks", "Publish it publicly in TLI Companion's build section"));
    publish->setObjectName("shareLinkPublish");
    publish->setToolTip(QCoreApplication::translate("BuildLinks", "Opens TLI Companion in your browser once the link is made. You log in there and confirm; "
        "until you do, only people with the link can see the build."));
    layout->addWidget(publish);
    auto* link = new QLineEdit;
    link->setObjectName("shareLinkUrl");
    link->setReadOnly(true);
    link->hide();
    layout->addWidget(link);
    auto* status = new QLabel;
    status->setObjectName("shareLinkStatus");
    status->setWordWrap(true);
    layout->addWidget(status);

    auto* row = new QHBoxLayout;
    auto* make = new QPushButton(QCoreApplication::translate("BuildLinks", "Create link"));
    make->setObjectName("shareLinkCreate");
    auto* copy = new QPushButton(QCoreApplication::translate("BuildLinks", "Copy link"));
    auto* open = new QPushButton(QCoreApplication::translate("BuildLinks", "Open in browser"));
    auto* remove = new QPushButton(QCoreApplication::translate("BuildLinks", "Remove link"));
    remove->setObjectName("shareLinkRemove");
    auto* close = new QPushButton(QCoreApplication::translate("BuildLinks", "Close"));
    for (QPushButton* b : {copy, open, remove}) b->hide();
    row->addWidget(make);
    row->addWidget(copy);
    row->addWidget(open);
    row->addWidget(remove);
    row->addStretch();
    row->addWidget(close);
    layout->addLayout(row);
    QObject::connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);
    QObject::connect(copy, &QPushButton::clicked, &dialog, [link] { QGuiApplication::clipboard()->setText(link->text()); });
    QObject::connect(open, &QPushButton::clicked, &dialog, [link] { QDesktopServices::openUrl(QUrl(link->text())); });
    auto shown = std::make_shared<QString>();   // the link's id, once made
    QObject::connect(make, &QPushButton::clicked, &dialog, [=, &dialog] {
        make->setEnabled(false);
        status->setText(QCoreApplication::translate("BuildLinks", "Uploading..."));
        createLink(&dialog, history->isChecked() ? whole : alone, title->text(), author->text(), [=](bool ok, const Created& made, const QString& error) {
            if (!ok) {
                status->setText("<span style='color:" + theme::css(theme::current().error) + "'>" + QCoreApplication::translate("BuildLinks", "No link made: %1").arg(error.toHtmlEscaped()) + "</span>");
                make->setEnabled(true);
                return;
            }
            *shown = made.id;
            link->setText(made.url);
            link->show();
            QGuiApplication::clipboard()->setText(made.url);
            status->setText(made.created ? QCoreApplication::translate("BuildLinks", "Link made and copied.") : QCoreApplication::translate("BuildLinks", "This build was shared before: here is its link, copied."));
            make->hide();
            title->setEnabled(false);
            history->setEnabled(false);
            author->setEnabled(false);
            copy->show();
            open->show();
            remove->setVisible(!deleteKey(made.id).isEmpty());
            publish->setEnabled(false);
            if (!publish->isChecked()) return;
            const QUrl page = publishPage(made.id);
            if (page.isEmpty())
                status->setText(status->text() + " " + QCoreApplication::translate("BuildLinks", "It can't be published from here: this copy of TorchOfBuilding "
                    "did not make the link. Change the title to make a new one."));
            else if (QDesktopServices::openUrl(page))
                status->setText(status->text() + " " + QCoreApplication::translate("BuildLinks", "Confirm in your browser to publish it."));
            else
                status->setText(status->text() + " " + QCoreApplication::translate("BuildLinks", "Your browser did not open, so it is not published."));
        });
    });
    QObject::connect(remove, &QPushButton::clicked, &dialog, [=, &dialog] {
        remove->setEnabled(false);
        removeLink(&dialog, *shown, [=](bool ok, const QString& error) {
            if (!ok) {
                status->setText("<span style='color:" + theme::css(theme::current().error) + "'>" + QCoreApplication::translate("BuildLinks", "Not removed: %1").arg(error.toHtmlEscaped()) + "</span>");
                remove->setEnabled(true);
                return;
            }
            status->setText(QCoreApplication::translate("BuildLinks", "Link removed: it no longer opens anywhere."));
            for (QPushButton* b : {copy, open, remove}) b->hide();
            link->hide();
        });
    });
    dialog.resize(600, 360);
    dialog.exec();
}

} // namespace buildlinks
