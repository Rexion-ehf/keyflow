#pragma once

#include <QVariantMap>

#include "filepicker.h"

class QDBusPendingCallWatcher;

// xdg-desktop-portal file chooser. Adapted from Omacut's PortalFilePicker
// (MIT, David Heinemeier Hansson): a request whose Response never arrives is
// closed and replaced, and the Response subscription is installed before the
// call so a fast portal cannot answer before we are listening.
class PortalFilePicker : public FilePicker {
    Q_OBJECT

public:
    explicit PortalFilePicker(QObject *parent = nullptr);
    ~PortalFilePicker() override;

    void openMidi() override;
    void pickAudio(QWindow *parent, Callback done) override;

private slots:
    void handleResponse(uint response, const QVariantMap &results);

private:
    void requestFile(const QString &method, const QString &title, QVariantMap options);
    bool connectToRequestPath(const QString &path);
    void clearPending();
    void closePendingRequest();
    void finishAudio(const QString &path);

    QString m_pendingPath;
    bool m_pending = false;
    bool m_pickingAudio = false;
    Callback m_audioCallback;
    int m_pendingGeneration = 0;
    QDBusPendingCallWatcher *m_pendingWatcher = nullptr;
};
