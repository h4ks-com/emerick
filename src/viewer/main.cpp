#include <QCommandLineParser>
#include <QDir>
#include <QGuiApplication>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QQuickView>
#include <QTimer>
#include <QUrl>
#include <exception>

#include "viewer.hpp"

#ifdef Q_OS_WASM
#include <emscripten/val.h>

#include <string>
#include <utility>
#endif

using emerick::viewer::DynamicState;
using emerick::viewer::Viewer;

namespace {

constexpr int kWidth = 1280;
constexpr int kHeight = 720;

void reportLoadError(const QString& error) {
    qWarning().noquote() << error;
#ifdef Q_OS_WASM
    emscripten::val::global().call<void>("emerickLoadError", error.toStdString());
#endif
}

#ifdef Q_OS_WASM
constexpr int kAudioPollMs = 30;

emscripten::val mixElement() {
    return emscripten::val::global("document").call<emscripten::val>("getElementById", std::string{"mix"});
}

// The page's emerickDynamic object wraps the runtime player and only exists once the song has loaded, so every call
// waits for it. emerickSongState says whether the song is loading, ready or failed, and is unset without a song.
emscripten::val dynamicPlayer() { return emscripten::val::global("emerickDynamic"); }

std::string songState() {
    const emscripten::val state = emscripten::val::global("emerickSongState");
    return state.isUndefined() ? std::string{} : state.as<std::string>();
}

bool mixPlays() {
    const std::string state = songState();
    return state.empty() || state == "failed";
}

// The page's <audio id="mix"> plays the mix the service renders; its time moves the playhead while it plays.
// A paused or missing mix keeps its time at 0, so we leave the playhead where the person put it. A song that failed
// to load leaves the mix, so we show the tracks, once.
void followMix(Viewer& viewer, QObject* owner) {
    auto* timer = new QTimer(owner);
    QObject::connect(timer, &QTimer::timeout, owner, [&viewer, failureShown = false]() mutable {
        if (!failureShown && songState() == "failed") {
            failureShown = true;
            viewer.project.setSongFailed(true);
            viewer.nav.setPartsOpen(false);
        }
        if (!mixPlays()) {
            return;
        }
        if (const emscripten::val mix = mixElement(); !mix.isNull()) {
            const bool playing = !mix["paused"].as<bool>();
            viewer.project.setPlaying(playing);
            if (playing) {
                viewer.project.setPositionSeconds(mix["currentTime"].as<double>());
            }
        }
    });
    timer->start(kAudioPollMs);
    QObject::connect(&viewer.registry, &emerick::viewer::ViewerRegistry::seekRequested, owner, [](double at) {
        if (emscripten::val mix = mixElement(); !mix.isNull() && mixPlays()) {
            mix.set("currentTime", at);
        }
    });
    QObject::connect(&viewer.registry, &emerick::viewer::ViewerRegistry::playToggled, owner, [&viewer] {
        if (emscripten::val mix = mixElement(); !mix.isNull() && mixPlays()) {
            if (mix["paused"].as<bool>()) {
                mix.set("currentTime", viewer.project.positionSeconds());
                mix.call<void>("play");
            } else {
                mix.call<void>("pause");
            }
        }
    });
    QObject::connect(&viewer.registry, &emerick::viewer::ViewerRegistry::pauseRequested, owner, [] {
        if (emscripten::val mix = mixElement(); !mix.isNull() && mixPlays()) {
            mix.call<void>("pause");
        }
    });
}

constexpr int kRuntimePollMs = 30;

// The player reports null for the part that plays or waits and for the tick a change plays at, while none does.
std::string textOf(const emscripten::val& value) { return value.isNull() ? std::string{} : value.as<std::string>(); }

DynamicState runtimeState(const emscripten::val& state) {
    return {.playing = state["playing"].as<bool>(),
            .playingPart = textOf(state["playingPart"]),
            .queuedPart = textOf(state["queuedPart"]),
            .queuedAt = state["queuedAtTicks"].isNull() ? 0 : static_cast<qint64>(state["queuedAtTicks"].as<double>()),
            .positionTicks = static_cast<qint64>(state["positionTicks"].as<double>())};
}

void followRuntime(Viewer& viewer, QObject* owner) {
    auto* timer = new QTimer(owner);
    QObject::connect(timer, &QTimer::timeout, owner, [&viewer] {
        if (const emscripten::val player = dynamicPlayer(); !player.isUndefined()) {
            viewer.project.setDynamicState(runtimeState(player.call<emscripten::val>("state")));
        }
    });
    timer->start(kRuntimePollMs);
    const auto call = [](const char* method, const auto&... arguments) {
        if (const emscripten::val player = dynamicPlayer(); !player.isUndefined()) {
            player.call<void>(method, arguments...);
        }
    };
    auto& registry = viewer.registry;
    QObject::connect(&registry, &emerick::viewer::ViewerRegistry::partPlayRequested, owner,
                     [call](const QString& part, const QString& when, const QString& via) {
                         call("play", part.toStdString(), when.toStdString(), via.toStdString());
                     });
    QObject::connect(&registry, &emerick::viewer::ViewerRegistry::partEventRequested, owner,
                     [call](const QString& event) { call("event", event.toStdString()); });
    QObject::connect(&registry, &emerick::viewer::ViewerRegistry::gameParamRequested, owner,
                     [call](const QString& param, double value) { call("setParam", param.toStdString(), value); });
    QObject::connect(&registry, &emerick::viewer::ViewerRegistry::playToggled, owner,
                     [call, &viewer] { call("toggle", viewer.project.firstPart().toStdString()); });
    QObject::connect(&registry, &emerick::viewer::ViewerRegistry::pauseRequested, owner, [call] { call("stop"); });
}

// The session reports its position a few times a second, so we move the playhead on by the time since the report.
void followLive(Viewer& viewer, QObject* owner) {
    auto* timer = new QTimer(owner);
    QObject::connect(timer, &QTimer::timeout, owner, [&viewer, shown = -1.0, viewShown = false]() mutable {
        const emscripten::val live = emscripten::val::global("emerickLive");
        if (live.isUndefined() || live["revision"].isNull()) {
            return;
        }
        if (const auto revision = live["revision"].as<double>(); revision != shown) {
            shown = revision;
            if (const QString error = viewer.follow(QByteArray::fromStdString(live["document"].as<std::string>()));
                !error.isEmpty()) {
                reportLoadError(error);
            } else if (!std::exchange(viewShown, true)) {
                viewer.showView();
            }
        }
        const emscripten::val reported = live.call<emscripten::val>("state");
        DynamicState state = runtimeState(reported);
        if (state.playing) {
            state.positionTicks += viewer.project.document().tempo.secondsToTicks(reported["ageSeconds"].as<double>());
        }
        viewer.project.setDynamicState(state);
    });
    timer->start(kRuntimePollMs);
}
#endif

void loadProject(Viewer& viewer, QNetworkAccessManager& network, const QUrl& url) {
    QNetworkReply* reply = network.get(QNetworkRequest{url});
    QObject::connect(reply, &QNetworkReply::finished, &viewer.project, [&viewer, reply] {
        const QString error =
            reply->error() == QNetworkReply::NoError
                ? viewer.load(reply->readAll(),
                              reply->url().adjusted(QUrl::RemoveFilename | QUrl::StripTrailingSlash).fileName())
                : reply->errorString();
        if (!error.isEmpty()) {
            reportLoadError(error);
        }
        reply->deleteLater();
    });
}

int run(int argc, char** argv) {
    const QGuiApplication application(argc, argv);
    QCommandLineParser parser;
    parser.addPositionalArgument("project", "URL or path of the project.json to show.");
    const QCommandLineOption bundle("bundle", "URL of the bundle folder the peak files sit in.", "url");
    const QCommandLineOption live("live", "Follow the live session the page streams, with no audio.");
    parser.addOption(bundle);
    parser.addOption(live);
    parser.process(application);

    const QUrl project = QUrl::fromUserInput(parser.positionalArguments().value(0, QStringLiteral("project.json")),
                                             QDir::currentPath(), QUrl::AssumeLocalFile);
    Viewer viewer;
    viewer.peaks.setBundle(parser.isSet(bundle) ? QUrl{parser.value(bundle)} : project.adjusted(QUrl::RemoveFilename));
    viewer.exposeToQml();

    QQuickView view;
    view.setResizeMode(QQuickView::SizeRootObjectToView);
    view.loadFromModule("Emerick.Viewer", "Viewer");
    if (view.status() == QQuickView::Error) {
        return 1;
    }
    view.resize(kWidth, kHeight);
    QNetworkAccessManager network;
    if (parser.isSet(live)) {
#ifdef Q_OS_WASM
        followLive(viewer, &view);
#endif
    } else {
#ifdef Q_OS_WASM
        followMix(viewer, &view);
        followRuntime(viewer, &view);
#endif
        loadProject(viewer, network, project);
    }
#ifdef Q_OS_WASM
    // A full screen window fills the page's container without a title bar, and taking focus gives it the keys.
    view.showFullScreen();
    view.requestActivate();
#else
    view.show();
#endif
    return QGuiApplication::exec();
}

}  // namespace

int main(int argc, char** argv) {
    try {
        return run(argc, argv);
    } catch (const std::exception& error) {
        qCritical("%s", error.what());
        return 1;
    }
}
