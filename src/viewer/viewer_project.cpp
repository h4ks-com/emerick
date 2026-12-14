#include "viewer_project.hpp"

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

#include "emerick/app/project_view.hpp"
#include "emerick/app/track_rows.hpp"
#include "emerick/model/clip_edit.hpp"

namespace emerick::viewer {

void ViewerProject::setDocument(model::Document document, QString name) {
    document_ = std::move(document);
    name_ = std::move(name);
    gameValues_.clear();
    dynamic_ = {};
    emit projectChanged();
    emit partsChanged();
    emit gameParamsChanged();
}

QString ViewerProject::positionText() const { return app::positionText(document_.tempo, positionTicks_); }

void ViewerProject::setPlaying(bool playing) {
    if (playing != playing_) {
        playing_ = playing;
        emit transportChanged();
    }
}

QString ViewerProject::tempoText() const { return app::tempoText(document_.tempo); }

qint64 ViewerProject::endTicks() const { return model::projectEnd(document_); }

QVariantList ViewerProject::markers() const { return app::toVariant(app::markersState(document_)).toList(); }

QVariantMap ViewerProject::cycle() const { return app::cycleEntry(document_.cycle); }

QVariantList ViewerProject::masterInserts() const { return app::insertList(document_.master.inserts); }

void ViewerProject::setPositionSeconds(double seconds) {
    setPositionTicks(document_.tempo.secondsToTicks(std::max(0.0, seconds)));
}

void ViewerProject::setPositionTicks(qint64 ticks) {
    if (ticks != positionTicks_) {
        positionTicks_ = ticks;
        emit transportChanged();
    }
}

void ViewerProject::setSongFailed(bool failed) {
    if (failed != songFailed_) {
        songFailed_ = failed;
        emit projectChanged();
    }
}

const model::Marker* ViewerProject::playingPart() const {
    return playing_ ? model::findMarker(document_, model::MarkerId{dynamic_.playingPart}) : nullptr;
}

QString ViewerProject::firstPart() const {
    const std::vector<const model::Marker*> parts = model::parts(document_);
    return parts.empty() ? QString{} : QString::fromStdString(parts.front()->id.value);
}

QVariantMap ViewerProject::parts() const {
    const app::PartsNow now{
        .playing = playingPart(),
        .queued = dynamic_.queuedPart.empty()
                      ? std::nullopt
                      : std::optional{app::QueuedPart{model::MarkerId{dynamic_.queuedPart}, dynamic_.queuedAt}}};
    return app::toVariant(app::partsView(document_, now, positionTicks_, ticksPerBeat(), playing_)).toMap();
}

QVariantList ViewerProject::gameParams() const { return app::gameParamsList(document_, gameValues_); }

void ViewerProject::setDynamicState(const DynamicState& state) {
    const bool changed = state.playing != dynamic_.playing || state.playingPart != dynamic_.playingPart ||
                         state.queuedPart != dynamic_.queuedPart || state.queuedAt != dynamic_.queuedAt;
    dynamic_ = state;
    setPlaying(state.playing);
    if (state.playing) {
        setPositionTicks(state.positionTicks);
    }
    if (changed || state.playing) {
        emit partsChanged();
    }
}

void ViewerProject::setGameValue(const QString& id, double value) {
    gameValues_[id.toStdString()] = value;
    emit gameParamsChanged();
}

qint64 ViewerProject::placed(qint64 ticks, int /*modifiers*/) { return ticks; }

QString ViewerProject::ticksText(qint64 ticks, bool duration) const {
    return app::ticksText(document_.tempo, ticks, duration);
}

QVariantList ViewerProject::fadeCurve(const QString& shape, double curve) { return app::fadeCurvePoints(shape, curve); }

double ViewerProject::curveThroughMidpoint(const QString& shape, double gain) {
    return app::fadeCurveThroughMidpoint(shape, gain);
}

}  // namespace emerick::viewer
