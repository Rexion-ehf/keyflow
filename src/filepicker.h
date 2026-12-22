#pragma once

#include <QObject>
#include <QUrl>
#include <functional>

class QWindow;

// The open dialog. Tests pass a fake; the app uses the desktop portal.
class FilePicker : public QObject {
    Q_OBJECT

public:
    using Callback = std::function<void(const QString &path)>;

    explicit FilePicker(QObject *parent = nullptr) : QObject(parent) {}
    ~FilePicker() override = default;

    virtual void openMidi() = 0;
    virtual void pickAudio(QWindow *parent, Callback done) = 0;

signals:
    void openSelected(const QUrl &url);
    void failed(const QString &message);
};
