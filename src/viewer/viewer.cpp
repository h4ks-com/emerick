#include "viewer.hpp"

#include <QQmlEngine>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>

#include "emerick/app/clip_notes.hpp"
#include "emerick/app/control_curve.hpp"
#include "emerick/app/enums.hpp"
#include "emerick/app/view_state.hpp"
#include "emerick/app/waveform.hpp"
#include "emerick/model/json.hpp"

namespace emerick::viewer {

namespace {

// A project saved without its view opens with each automated track's first lane on show.
void showAutomation(const model::Document& document, app::Nav& nav) {
    QVariantMap lanes;
    for (const model::Track& track : document.tracks) {
        if (!track.automation.empty()) {
            lanes.insert(QString::fromStdString(track.id.value),
                         QStringList{QString::fromStdString(track.automation.front().param)});
        }
    }
    nav.setAutomationLanes(lanes);
    nav.setAutomationOpen(!lanes.isEmpty());
}

}  // namespace

Viewer::Viewer() {
    QObject::connect(&registry, &ViewerRegistry::seekRequested, &project,
                     [this](double seconds) { project.setPositionSeconds(seconds); });
    QObject::connect(&registry, &ViewerRegistry::gameParamRequested, &project,
                     [this](const QString& param, double value) { project.setGameValue(param, value); });
    const auto showPosition = [this] { clock.show(project.document().tempo, project.positionTicks()); };
    QObject::connect(&project, &ViewerProject::transportChanged, &clock, showPosition);
    QObject::connect(&project, &ViewerProject::projectChanged, &clock, showPosition);
}

void Viewer::exposeToQml() {
    qmlRegisterUncreatableMetaObject(app::staticMetaObject, "Emerick.App", 1, 0, "App", "App only holds enums");
    qmlRegisterSingletonInstance("Emerick.App", 1, 0, "Registry", &registry);
    qmlRegisterSingletonInstance("Emerick.App", 1, 0, "Nav", &nav);
    qmlRegisterSingletonInstance("Emerick.App", 1, 0, "Project", &project);
    qmlRegisterSingletonInstance("Emerick.App", 1, 0, "Tracks", &tracks);
    qmlRegisterSingletonInstance("Emerick.App", 1, 0, "Meters", &meters);
    qmlRegisterSingletonInstance("Emerick.App", 1, 0, "Analysis", &analysis);
    qmlRegisterSingletonInstance("Emerick.App", 1, 0, "Peaks", &peaks);
    qmlRegisterSingletonInstance("Emerick.App", 1, 0, "Clock", &clock);
    qmlRegisterType<app::ClipNotes>("Emerick.App", 1, 0, "ClipNotes");
    qmlRegisterType<app::ControlCurve>("Emerick.App", 1, 0, "ControlCurve");
    qmlRegisterType<app::Waveform>("Emerick.App", 1, 0, "Waveform");
}

QString Viewer::load(const QByteArray& json, const QString& name) {
    try {
        project.setDocument(model::documentFromJson(nlohmann::json::parse(json.toStdString())), name);
    } catch (const nlohmann::json::exception& error) {
        return QString::fromUtf8(error.what());
    } catch (const std::runtime_error& error) {
        return QString::fromUtf8(error.what());
    }
    showView();
    return {};
}

QString Viewer::follow(const QByteArray& snapshot) {
    try {
        const nlohmann::json json = nlohmann::json::parse(snapshot.toStdString());
        project.setDocument(model::documentFromJson(json.at("document")),
                            QString::fromStdString(json.value("name", std::string{})));
    } catch (const nlohmann::json::exception& error) {
        return QString::fromUtf8(error.what());
    } catch (const std::runtime_error& error) {
        return QString::fromUtf8(error.what());
    }
    return {};
}

void Viewer::showView() {
    if (project.document().view.empty()) {
        showAutomation(project.document(), nav);
    } else {
        app::applyViewState(nav, project.document().view);
    }
    nav.setPartsOpen(project.hasParts());
}

}  // namespace emerick::viewer
