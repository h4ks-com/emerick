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
#endif

using emerick::viewer::DynamicState;
using emerick::viewer::Viewer;

namespace {

constexpr int kWidth = 1280;
constexpr int kHeight = 720;

#ifdef Q_OS_WASM
constexpr int kAudioPollMs = 30;

emscripten::val mixElement() {
    return emscripten::val::global("document").call<emscripten::val>("getElementById", std::string{"mix"});
}

// The page's <audio id="mix"> plays the mix the service renders; its time moves the playhead while it plays.
// A paused or missing mix keeps its time at 0, so we leave the playhead where the person put it.
void followMix(Viewer& viewer, QObject* owner) {
    auto* timer = new QTimer(owner);
    QObject::connect(timer, &QTimer::timeout, owner, [&viewer] {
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
        if (emscripten::val mix = mixElement(); !mix.isNull()) {
            mix.set("currentTime", at);
        }
    });
    QObject::connect(&viewer.registry, &emerick::viewer::ViewerRegistry::playToggled, owner, [&viewer] {
        if (emscripten::val mix = mixElement(); !mix.isNull()) {
            if (mix["paused"].as<bool>()) {
                mix.set("currentTime", viewer.project.positionSeconds());
                mix.call<void>("play");
            } else {
                mix.call<void>("pause");
            }
        }
    });
    QObject::connect(&viewer.registry, &emerick::viewer::ViewerRegistry::pauseRequested, owner, [] {
        if (emscripten::val mix = mixElement(); !mix.isNull()) {
            mix.call<void>("pause");
        }
    });
}

constexpr int kRuntimePollMs = 30;

// The page's emerickDynamic object wraps the runtime player and only exists once the song has loaded, so every call
// waits for it.
emscripten::val dynamicPlayer() { return emscripten::val::global("emerickDynamic"); }

DynamicState runtimeState(const emscripten::val& player) {
    const emscripten::val state = player.call<emscripten::val>("state");
    return {.playing = state["playing"].as<bool>(),
            .playingPart = state["playingPart"].as<std::string>(),
            .queuedPart = state["queuedPart"].as<std::string>(),
            .queuedAt = static_cast<qint64>(state["queuedAtTicks"].as<double>()),
            .positionTicks = static_cast<qint64>(state["positionTicks"].as<double>())};
}

void followRuntime(Viewer& viewer, QObject* owner) {
    auto* timer = new QTimer(owner);
    QObject::connect(timer, &QTimer::timeout, owner, [&viewer] {
        if (const emscripten::val player = dynamicPlayer(); !player.isUndefined()) {
            viewer.project.setDynamicState(runtimeState(player));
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
                     [call](const QString& part) { call("play", part.toStdString()); });
    QObject::connect(&registry, &emerick::viewer::ViewerRegistry::partEventRequested, owner,
                     [call](const QString& event) { call("event", event.toStdString()); });
    QObject::connect(&registry, &emerick::viewer::ViewerRegistry::gameParamRequested, owner,
                     [call](const QString& param, double value) { call("setParam", param.toStdString(), value); });
    QObject::connect(&registry, &emerick::viewer::ViewerRegistry::playToggled, owner, [call] { call("toggle"); });
    QObject::connect(&registry, &emerick::viewer::ViewerRegistry::pauseRequested, owner, [call] { call("stop"); });
}
#endif

void reportLoadError(const QString& error) {
    qWarning().noquote() << error;
#ifdef Q_OS_WASM
    emscripten::val::global().call<void>("emerickLoadError", error.toStdString());
#endif
}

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
    parser.addOption(bundle);
    const QCommandLineOption dynamic("dynamic", "Play the song through the page's runtime in place of its mix.");
    parser.addOption(dynamic);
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
#ifdef Q_OS_WASM
    if (parser.isSet(dynamic)) {
        followRuntime(viewer, &view);
    } else {
        followMix(viewer, &view);
    }
#endif
    QNetworkAccessManager network;
    loadProject(viewer, network, project);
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
