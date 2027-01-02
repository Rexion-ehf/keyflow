// Keyflow — piano practice with falling notes and a USB-MIDI keyboard.

#include <QByteArray>
#include <QGuiApplication>
#include <QIcon>
#include <QKeySequence>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>
#include <QUrl>

#include <cstdio>
#include <cstring>

#include "backend.h"
#include "theme.h"
#include "translator.h"

#ifndef KEYFLOW_VERSION
#define KEYFLOW_VERSION "0.2.1"
#endif

static void printHelp() {
    const QByteArray text =
        "Keyflow — piano practice with falling notes and a USB-MIDI keyboard.\n"
        "\n"
        "Usage: keyflow [options] [file.mid]\n"
        "\n"
        "  --playlist NAME   Start a built-in or library playlist\n"
        "  --demo            Start Demo Listen (with --playlist, auto-play it)\n"
        "  --tone NAME       Casio CDP-S150 tone: grand, mellow, bright, epiano,\n"
        "                    epiano2, epiano3, harpsichord, strings, organ, jazz-organ\n"
        "  --band            Keep each MIDI channel on its own Casio part and map\n"
        "                    General MIDI programs to the closest of the 10 tones\n"
        "  --drums-pc        In band mode, play the drum channel on the PC synth\n"
        "  --volume N        Demo/accompaniment volume 10-100 (default 65)\n"
        "  --hands both|left|right\n"
        "                    In demo mode, play both hands or only one hand\n"
        "  --split N         Hand split MIDI note when the file has one piano track\n"
        "  --train-loop      Start Train with Loop on, so the same drill repeats\n"
        "  --version         Show the version\n"
        "  --help            Show this help\n";
    fwrite(text.constData(), 1, size_t(text.size()), stdout);
}

int main(int argc, char *argv[]) {
    for (int i = 1; i < argc; ++i) {
        if (qstrcmp(argv[i], "--help") == 0 || qstrcmp(argv[i], "-h") == 0) {
            printHelp();
            return 0;
        }
        if (qstrcmp(argv[i], "--version") == 0) {
            const QByteArray text = QByteArray("keyflow ") + KEYFLOW_VERSION + "\n";
            fwrite(text.constData(), 1, size_t(text.size()), stdout);
            return 0;
        }
    }

    QGuiApplication app(argc, argv);
    app.setApplicationName("keyflow");
    app.setApplicationVersion(KEYFLOW_VERSION);

    // Matches the window to keyflow.desktop, so the compositor (Wayland app_id)
    // and the launcher pick up the installed icon. The compiled-in copy covers
    // a run from build/, and needs qt6-svg's icon engine.
    app.setDesktopFileName("keyflow");
    app.setWindowIcon(QIcon::fromTheme("keyflow", QIcon(":/keyflow.svg")));

    QQuickStyle::setStyle("Material");

    // Installed before anything is translated, and every qsTr() binding is
    // re-evaluated when the Omarchy language changes.
    Translator translator;
    app.installTranslator(&translator);

    Theme theme;
    Backend backend;

    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    QObject::connect(&translator, &Translator::changed, &backend, &Backend::retranslate);

    const QStringList arguments = app.arguments();
    QString startupPlaylist;
    QString startupTone;
    bool startupDemo = false;
    bool startupBand = false;
    bool startupDrumsPc = false;
    bool startupTrainLoop = false;
    QString startupHands;
    int startupVolume = -1;
    int startupSplit = -1;
    for (int i = 1; i < arguments.size(); ++i) {
        const QString &arg = arguments.at(i);
        if (arg == QLatin1String("--playlist") && i + 1 < arguments.size()) {
            startupPlaylist = arguments.at(++i);
        } else if (arg == QLatin1String("--demo")) {
            startupDemo = true;
        } else if (arg == QLatin1String("--tone") && i + 1 < arguments.size()) {
            startupTone = arguments.at(++i);
        } else if (arg == QLatin1String("--band")) {
            startupBand = true;
        } else if (arg == QLatin1String("--drums-pc")) {
            startupDrumsPc = true;
        } else if (arg == QLatin1String("--train-loop")) {
            startupTrainLoop = true;
        } else if (arg == QLatin1String("--volume") && i + 1 < arguments.size()) {
            startupVolume = arguments.at(++i).toInt();
        } else if (arg == QLatin1String("--hands") && i + 1 < arguments.size()) {
            startupHands = arguments.at(++i);
        } else if (arg == QLatin1String("--split") && i + 1 < arguments.size()) {
            startupSplit = arguments.at(++i).toInt();
        } else if (arg == QLatin1String("--help") || arg == QLatin1String("-h")) {
            printHelp();
            return 0;
        } else if (!arg.startsWith('-')) {
            backend.loadMidiFile(arg);
            break;
        }
    }
    if (!startupTone.isEmpty() && !backend.setToneByName(startupTone)) {
        fprintf(stderr, "Unknown tone '%s'. Try --help.\n", qPrintable(startupTone));
        return 1;
    }
    if (startupBand)
        backend.setBandMode(true);
    if (startupDrumsPc)
        backend.setDrumsToPc(true);
    if (startupTrainLoop) {
        backend.setView(1);
        backend.setDrillLoop(true);
    }
    if (startupVolume >= 0)
        backend.setPlaybackVolume(startupVolume);
    if (startupSplit >= 0)
        backend.setSplitPoint(startupSplit);
    if (!startupHands.isEmpty() && !backend.setDemoHandsByName(startupHands)) {
        fprintf(stderr, "Unknown --hands value '%s'. Use both, left, or right.\n", qPrintable(startupHands));
        return 1;
    }
    if (!startupPlaylist.isEmpty())
        backend.startPlaylistByName(startupPlaylist, startupDemo);
    else if (startupDemo) {
        backend.setDemoMode(true);
        backend.setPlaying(true);
    }
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;

    // `omarchy agent look app` runs the app offscreen with these set, to see
    // the window without a display: size it to OMARCHY_LOOK_SIZE when given,
    // press the keys in OMARCHY_LOOK_KEYS through the window's Shortcuts,
    // save it once it has settled, and quit.
    if (const QString shot = qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT"); !shot.isEmpty()) {
        const QStringList size = qEnvironmentVariable("OMARCHY_LOOK_SIZE").split('x');
        if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()); window && size.size() == 2)
            window->resize(size[0].toInt(), size[1].toInt());
        // KEYFLOW_LOOK_SETUP stages the real window for a documentation shot:
        // practice-loop, train-chord, or midi-band. It is ignored unless a
        // screenshot path is set.
        const QString setup = qEnvironmentVariable("KEYFLOW_LOOK_SETUP");
        if (setup == QLatin1String("practice-loop")) {
            backend.setView(0);
            backend.setWaitMode(false);
            backend.setDemoMode(true);
            backend.setSongLoop(true);
            backend.setPlaying(false);
            backend.seekPractice(2800);
            backend.setLoopPointA();
            backend.seekPractice(7200);
            backend.setLoopPointB();
            backend.seekPractice(4800);
        } else if (setup == QLatin1String("train-chord")) {
            backend.setView(1);
            backend.setDrillMode(QStringLiteral("chords"));
            backend.setDrillLoop(true);
            backend.setDrillShowHints(true);
            const QVariantList notes = backend.drillTargetNotes();
            for (int i = 0; i + 1 < notes.size(); ++i)
                backend.simulateNoteOn(notes.at(i).toInt());
        } else if (setup == QLatin1String("midi-band")) {
            backend.setView(2);
            backend.setToneByName(QStringLiteral("organ"));
            backend.setBandMode(true);
        }
        const QStringList keys = qEnvironmentVariable("OMARCHY_LOOK_KEYS").split(' ', Qt::SkipEmptyParts);
        for (int i = 0; i < keys.size(); ++i) {
            QTimer::singleShot(800 + i * 300, &app, [&engine, key = QKeySequence(keys[i])] {
                for (QObject *shortcut : engine.rootObjects().constFirst()->findChildren<QObject *>()) {
                    if (qstrcmp(shortcut->metaObject()->className(), "QQuickShortcut") == 0
                        && shortcut->property("enabled").toBool()
                        && QKeySequence(shortcut->property("sequence").toString()) == key) {
                        QMetaObject::invokeMethod(shortcut, "activated");
                        break;
                    }
                }
            });
        }
        const int delay = qEnvironmentVariableIsSet("OMARCHY_LOOK_DELAY_MS") ? qEnvironmentVariableIntValue("OMARCHY_LOOK_DELAY_MS") : 1500;
        QTimer::singleShot(800 + keys.size() * 300 + delay, &app, [&engine, shot] {
            if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()))
                window->grabWindow().save(shot);
            QCoreApplication::quit();
        });
    }

    return app.exec();
}
