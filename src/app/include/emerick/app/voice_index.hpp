#pragma once

#include <QNetworkAccessManager>
#include <QObject>
#include <QUrl>
#include <optional>
#include <string>
#include <vector>

#include "emerick/app/registry.hpp"

namespace emerick::app {

inline constexpr const char* kOpenUtauIndexSetting = "voices.openUtauIndex";
inline constexpr const char* kOpenUtauIndexUrl = "https://openutau.github.io/svs-index/registry/v1/singers/all.json";

// Every field has a default so designated initializers can skip it. NOLINTBEGIN(readability-redundant-member-init)

// One voicebank of OpenUtau's public index. Only one with a fileUrl downloads directly; the others name a page where
// the user downloads it by hand.
struct Singer {
    std::string id = {};
    std::string name = {};
    std::vector<std::string> kinds = {};
    std::vector<std::string> languages = {};
    std::vector<std::string> authors = {};
    std::string homepage = {};
    std::string page = {};
    std::string fileUrl = {};
};

// NOLINTEND(readability-redundant-member-init)

// The voicebanks of the index's singers-all JSON, one per variant of each singer, or AppError when it has no items.
std::vector<Singer> parseSingerIndex(const Json& index);

Json singerJson(const Singer& singer);

// OpenUtau's public voicebank index, which we fetch once a run while voices.openUtauIndex is on.
class VoiceCatalog : public QObject {
    Q_OBJECT

public:
    VoiceCatalog(const Registry& registry, QNetworkAccessManager& network, QUrl url, QObject* parent = nullptr);
    ~VoiceCatalog() override;
    VoiceCatalog(const VoiceCatalog&) = delete;
    VoiceCatalog& operator=(const VoiceCatalog&) = delete;
    VoiceCatalog(VoiceCatalog&&) = delete;
    VoiceCatalog& operator=(VoiceCatalog&&) = delete;

    [[nodiscard]] bool enabled() const;
    // Starts fetching the index unless the run has it already or fetches it now.
    void fetch();
    [[nodiscard]] bool fetching() const { return reply_ != nullptr; }
    [[nodiscard]] const Singer& find(const std::string& id) const;
    [[nodiscard]] Json json() const;

signals:
    void changed();

private:
    void fetched();

    const Registry& registry_;
    QNetworkAccessManager& network_;
    QUrl url_;
    std::optional<std::vector<Singer>> singers_;
    QNetworkReply* reply_ = nullptr;
    std::string error_;
};

}  // namespace emerick::app
