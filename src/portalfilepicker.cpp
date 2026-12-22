#include "portalfilepicker.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDir>
#include <QRandomGenerator>

namespace {

struct PortalFilterRule {
    uint type = 0;
    QString pattern;
};

using PortalFilterRules = QList<PortalFilterRule>;

struct PortalFileFilter {
    QString name;
    PortalFilterRules rules;
};

using PortalFileFilters = QList<PortalFileFilter>;

QDBusArgument &operator<<(QDBusArgument &argument, const PortalFilterRule &rule) {
    argument.beginStructure();
    argument << rule.type << rule.pattern;
    argument.endStructure();
    return argument;
}

const QDBusArgument &operator>>(const QDBusArgument &argument, PortalFilterRule &rule) {
    argument.beginStructure();
    argument >> rule.type >> rule.pattern;
    argument.endStructure();
    return argument;
}

QDBusArgument &operator<<(QDBusArgument &argument, const PortalFileFilter &filter) {
    argument.beginStructure();
    argument << filter.name << filter.rules;
    argument.endStructure();
    return argument;
}

const QDBusArgument &operator>>(const QDBusArgument &argument, PortalFileFilter &filter) {
    argument.beginStructure();
    argument >> filter.name >> filter.rules;
    argument.endStructure();
    return argument;
}

void registerPortalTypes() {
    static const bool registered = [] {
        qDBusRegisterMetaType<PortalFilterRule>();
        qDBusRegisterMetaType<PortalFilterRules>();
        qDBusRegisterMetaType<PortalFileFilter>();
        qDBusRegisterMetaType<PortalFileFilters>();
        return true;
    }();
    Q_UNUSED(registered);
}

QString portalToken() {
    return QStringLiteral("keyflow_%1").arg(QRandomGenerator::global()->generate());
}

QByteArray portalPathBytes(const QString &path) {
    QByteArray bytes = path.toUtf8();
    bytes.append('\0');
    return bytes;
}

} // namespace

PortalFilePicker::PortalFilePicker(QObject *parent) : FilePicker(parent) {
    registerPortalTypes();
}

PortalFilePicker::~PortalFilePicker() {
    closePendingRequest();
    clearPending();
    finishAudio({});
}

void PortalFilePicker::openMidi() {
    finishAudio({});
    PortalFileFilter midi;
    midi.name = tr("MIDI files");
    midi.rules = {{1, QStringLiteral("audio/midi")},
                  {1, QStringLiteral("audio/x-midi")},
                  {0, QStringLiteral("*.mid")},
                  {0, QStringLiteral("*.midi")}};
    PortalFileFilter all;
    all.name = tr("All files");
    all.rules = {{0, QStringLiteral("*")}};

    QVariantMap options;
    options.insert(QStringLiteral("accept_label"), tr("Open"));
    options.insert(QStringLiteral("modal"), true);
    options.insert(QStringLiteral("multiple"), false);
    options.insert(QStringLiteral("current_folder"), portalPathBytes(QDir::homePath()));
    options.insert(QStringLiteral("filters"), QVariant::fromValue(PortalFileFilters{midi, all}));
    options.insert(QStringLiteral("current_filter"), QVariant::fromValue(midi));
    requestFile(QStringLiteral("OpenFile"), tr("Open a MIDI file"), options);
}

void PortalFilePicker::pickAudio(QWindow *parent, Callback done) {
    Q_UNUSED(parent);
    finishAudio({});
    m_audioCallback = std::move(done);
    m_pickingAudio = true;

    PortalFileFilter audio;
    audio.name = tr("Audio files");
    audio.rules = {{0, QStringLiteral("*.mp3")}, {0, QStringLiteral("*.wav")},  {0, QStringLiteral("*.flac")},
                   {0, QStringLiteral("*.ogg")}, {0, QStringLiteral("*.m4a")}, {0, QStringLiteral("*.opus")}};
    PortalFileFilter all;
    all.name = tr("All files");
    all.rules = {{0, QStringLiteral("*")}};

    QVariantMap options;
    options.insert(QStringLiteral("accept_label"), tr("Open"));
    options.insert(QStringLiteral("modal"), true);
    options.insert(QStringLiteral("multiple"), false);
    options.insert(QStringLiteral("current_folder"), portalPathBytes(QDir::homePath()));
    options.insert(QStringLiteral("filters"), QVariant::fromValue(PortalFileFilters{audio, all}));
    options.insert(QStringLiteral("current_filter"), QVariant::fromValue(audio));
    requestFile(QStringLiteral("OpenFile"), tr("Open an audio file"), options);
    if (!m_pending)
        finishAudio({});
}

void PortalFilePicker::finishAudio(const QString &path) {
    if (!m_audioCallback)
        return;
    Callback done = std::move(m_audioCallback);
    m_audioCallback = {};
    m_pickingAudio = false;
    done(path);
}

bool PortalFilePicker::connectToRequestPath(const QString &path) {
    m_pendingPath = path;
    return QDBusConnection::sessionBus().connect(QStringLiteral("org.freedesktop.portal.Desktop"), m_pendingPath,
                                                  QStringLiteral("org.freedesktop.portal.Request"), QStringLiteral("Response"),
                                                  this, SLOT(handleResponse(uint,QVariantMap)));
}

void PortalFilePicker::closePendingRequest() {
    if (m_pendingPath.isEmpty())
        return;
    // Direct send: QDBusInterface would block on Introspect if the portal is stuck.
    QDBusConnection::sessionBus().send(
        QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.portal.Desktop"), m_pendingPath,
                                       QStringLiteral("org.freedesktop.portal.Request"), QStringLiteral("Close")));
}

void PortalFilePicker::requestFile(const QString &method, const QString &title, QVariantMap options) {
    if (m_pending) {
        closePendingRequest();
        clearPending();
    }

    QDBusConnection bus = QDBusConnection::sessionBus();
    QDBusInterface portal(QStringLiteral("org.freedesktop.portal.Desktop"), QStringLiteral("/org/freedesktop/portal/desktop"),
                          QStringLiteral("org.freedesktop.portal.FileChooser"), bus);
    if (!portal.isValid()) {
        emit failed(tr("The XDG desktop portal file chooser is not available."));
        return;
    }

    const QString token = portalToken();
    options.insert(QStringLiteral("handle_token"), token);
    QString sender = bus.baseService().mid(1);
    sender.replace(QLatin1Char('.'), QLatin1Char('_'));
    const QString predicted = QStringLiteral("/org/freedesktop/portal/desktop/request/%1/%2").arg(sender, token);

    m_pending = true;
    if (!connectToRequestPath(predicted)) {
        clearPending();
        emit failed(tr("Could not listen for the portal file picker response."));
        return;
    }

    const int generation = ++m_pendingGeneration;
    auto *watcher = new QDBusPendingCallWatcher(portal.asyncCall(method, QString(), title, options), this);
    m_pendingWatcher = watcher;
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, generation] {
        QDBusPendingReply<QDBusObjectPath> reply = *watcher;
        watcher->deleteLater();
        if (m_pendingWatcher == watcher)
            m_pendingWatcher = nullptr;
        if (generation != m_pendingGeneration || !m_pending)
            return;
        if (reply.isError()) {
            const bool audio = m_pickingAudio;
            clearPending();
            emit failed(tr("The portal file picker failed: %1").arg(reply.error().message()));
            if (audio)
                finishAudio({});
            return;
        }
        const QString actual = reply.value().path();
        if (actual != m_pendingPath) {
            QDBusConnection::sessionBus().disconnect(QStringLiteral("org.freedesktop.portal.Desktop"), m_pendingPath,
                                                     QStringLiteral("org.freedesktop.portal.Request"), QStringLiteral("Response"),
                                                     this, SLOT(handleResponse(uint,QVariantMap)));
            if (!connectToRequestPath(actual)) {
                const bool audio = m_pickingAudio;
                clearPending();
                emit failed(tr("Could not listen for the portal file picker response."));
                if (audio)
                    finishAudio({});
            }
        }
    });
}

void PortalFilePicker::handleResponse(uint response, const QVariantMap &results) {
    const bool audio = m_pickingAudio;
    clearPending();
    const QStringList uris = results.value(QStringLiteral("uris")).toStringList();
    if (audio) {
        if (response != 0 || uris.isEmpty())
            finishAudio({});
        else
            finishAudio(QUrl(uris.first()).toLocalFile());
        return;
    }
    if (response != 0)
        return;
    if (uris.isEmpty())
        return;
    emit openSelected(QUrl(uris.first()));
}

void PortalFilePicker::clearPending() {
    if (m_pendingWatcher) {
        m_pendingWatcher->deleteLater();
        m_pendingWatcher = nullptr;
    }
    if (!m_pendingPath.isEmpty()) {
        QDBusConnection::sessionBus().disconnect(QStringLiteral("org.freedesktop.portal.Desktop"), m_pendingPath,
                                                 QStringLiteral("org.freedesktop.portal.Request"), QStringLiteral("Response"), this,
                                                 SLOT(handleResponse(uint,QVariantMap)));
    }
    m_pendingPath.clear();
    m_pending = false;
}
