#include "emerick/app/voice_index.hpp"

#include <QNetworkReply>
#include <QNetworkRequest>
#include <algorithm>
#include <ranges>
#include <string_view>
#include <utility>

#include "emerick/app/voicebank.hpp"

namespace emerick::app {

namespace {

constexpr std::string_view kLanguageTag = "lang:";
constexpr const char* kTurnOnIndex =
    "turn on Settings / Voices / Use OpenUtau's voicebank index (voices.openUtauIndex) to list the singers of "
    "OpenUtau's public index";

std::string text(const Json& object, const char* key) {
    const auto found = object.find(key);
    return found != object.end() && found->is_string() ? found->get<std::string>() : std::string{};
}

std::vector<std::string> texts(const Json& object, const char* key) {
    const auto found = object.find(key);
    if (found == object.end() || !found->is_array()) {
        return {};
    }
    return *found | std::views::filter(&Json::is_string) |
           std::views::transform([](const Json& entry) { return entry.get<std::string>(); }) |
           std::ranges::to<std::vector>();
}

std::string englishName(const Json& variant, const std::string& fallback) {
    const auto names = variant.find("names");
    if (names == variant.end() || !names->is_object()) {
        return fallback;
    }
    if (std::string english = text(*names, "en"); !english.empty()) {
        return english;
    }
    const auto first = std::ranges::find_if(*names, &Json::is_string);
    return first == names->end() ? fallback : first->get<std::string>();
}

Singer singer(const Json& item, const Json& variant) {
    const std::vector<std::string> tags = texts(variant, "tags");
    const std::string id = text(variant, "id");
    return {.id = id,
            .name = englishName(variant, id),
            .kinds = tags | std::views::filter([](const std::string& tag) {
                         return std::ranges::contains(kVoiceKindNames, std::string_view{tag});
                     }) |
                     std::ranges::to<std::vector>(),
            .languages = tags |
                         std::views::filter([](const std::string& tag) { return tag.starts_with(kLanguageTag); }) |
                         std::views::transform([](const std::string& tag) { return tag.substr(kLanguageTag.size()); }) |
                         std::ranges::to<std::vector>(),
            .authors = texts(item, "authors"),
            .homepage = text(item, "homepage_url"),
            .page = text(variant, "download_page_url"),
            .fileUrl = text(variant, "file_url")};
}

}  // namespace

std::vector<Singer> parseSingerIndex(const Json& index) {
    const auto items = index.is_object() ? index.find("items") : index.end();
    if (!index.is_object() || items == index.end() || !items->is_array()) {
        throw AppError("the voicebank index holds no items");
    }
    std::vector<Singer> singers;
    for (const Json& item : *items | std::views::filter(&Json::is_object)) {
        const auto variants = item.find("variants");
        if (variants == item.end() || !variants->is_array()) {
            continue;
        }
        for (const Json& variant : *variants | std::views::filter(&Json::is_object)) {
            if (Singer found = singer(item, variant); !found.id.empty()) {
                singers.push_back(std::move(found));
            }
        }
    }
    return singers;
}

Json singerJson(const Singer& singer) {
    return {{"id", singer.id},
            {"name", singer.name},
            {"kinds", singer.kinds},
            {"languages", singer.languages},
            {"authors", singer.authors},
            {"homepage", singer.homepage},
            {"page", singer.page},
            {"fileUrl", singer.fileUrl},
            {"installable", !singer.fileUrl.empty()}};
}

VoiceCatalog::VoiceCatalog(const Registry& registry, QNetworkAccessManager& network, QUrl url, QObject* parent)
    : QObject(parent), registry_(registry), network_(network), url_(std::move(url)) {
    connect(&registry_, &Registry::settingsChanged, this, &VoiceCatalog::changed);
}

VoiceCatalog::~VoiceCatalog() {
    if (reply_ != nullptr) {
        reply_->disconnect(this);
    }
}

bool VoiceCatalog::enabled() const { return registry_.settingValue(kOpenUtauIndexSetting).get<bool>(); }

void VoiceCatalog::fetch() {
    if (singers_ || fetching()) {
        return;
    }
    error_.clear();
    reply_ = network_.get(QNetworkRequest(url_));
    connect(reply_, &QNetworkReply::finished, this, [this] { fetched(); });
    emit changed();
}

void VoiceCatalog::fetched() {
    QNetworkReply* reply = std::exchange(reply_, nullptr);
    reply->deleteLater();
    if (reply->error() != QNetworkReply::NoError) {
        error_ = "cannot fetch OpenUtau's voicebank index: " + reply->errorString().toStdString();
    } else if (const Json index = Json::parse(reply->readAll().toStdString(), nullptr, false); index.is_discarded()) {
        error_ = "OpenUtau's voicebank index is not JSON";
    } else {
        try {
            singers_ = parseSingerIndex(index);
        } catch (const AppError& failed) {
            error_ = failed.what();
        }
    }
    emit changed();
}

const Singer& VoiceCatalog::find(const std::string& id) const {
    if (!singers_) {
        throw AppError(error_.empty() ? "OpenUtau's voicebank index is not loaded yet" : error_);
    }
    const auto found = std::ranges::find(*singers_, id, &Singer::id);
    if (found == singers_->end()) {
        throw AppError("OpenUtau's voicebank index has no singer " + id + "; voice.catalog lists them");
    }
    return *found;
}

Json VoiceCatalog::json() const {
    const bool on = enabled();
    const auto phase = [&]() -> const char* {
        if (!on) {
            return "off";
        }
        if (fetching()) {
            return "loading";
        }
        if (!error_.empty()) {
            return "failed";
        }
        return singers_ ? "ready" : "idle";
    };
    return {
        {"enabled", on},
        {"state", phase()},
        {"error", error_},
        {"message", on ? "" : kTurnOnIndex},
        {"singers", on && singers_ ? *singers_ | std::views::transform(singerJson) | std::ranges::to<Json::array_t>()
                                   : Json::array_t{}}};
}

}  // namespace emerick::app
