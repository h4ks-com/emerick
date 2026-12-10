#pragma once

#include <QNetworkAccessManager>
#include <QObject>
#include <QUrl>
#include <QVariantMap>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "emerick/app/nav.hpp"
#include "emerick/app/registry.hpp"
#include "emerick/app/voice_index.hpp"
#include "emerick/app/voicebank.hpp"

namespace emerick::app {

class VoiceDownload;

// Installs and removes singing voicebanks, one subfolder each in the voice folder, and the vocoders DiffSinger voices
// sing through, in its vocoder folder. An import extracts or copies into a temporary folder inside the voice folder,
// which we rename into place once it holds a voicebank, so a voice is either fully installed or absent. A download is
// keyed by its singer id, its url or the vocoder's name.
class Voices : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap state READ stateMap NOTIFY changed)

public:
    Voices(const Registry& registry, std::filesystem::path folder, QUrl indexUrl, std::vector<VocoderDownload> vocoders,
           QObject* parent = nullptr);
    ~Voices() override;
    Voices(const Voices&) = delete;
    Voices& operator=(const Voices&) = delete;
    Voices(Voices&&) = delete;
    Voices& operator=(Voices&&) = delete;

    [[nodiscard]] const std::filesystem::path& folder() const { return folder_; }
    [[nodiscard]] const Voice& find(const std::string& id) const;
    [[nodiscard]] const std::vector<Voice>& installed() const { return voices_; }
    [[nodiscard]] bool busy(const std::string& key) const { return downloads_.contains(key); }
    [[nodiscard]] Json listJson() const;
    // voiceJson with the voice's vocoder {name, installed, installable, terms}, or null when it needs none.
    [[nodiscard]] Json voiceState(const Voice& voice) const;
    [[nodiscard]] VoiceCatalog& catalog() { return catalog_; }
    [[nodiscard]] QVariantMap stateMap() const;
    // Reads the voice folder again, for voices added or removed by hand.
    void rescan();
    // What an install put in the voice folder: the id of a voice or the name of a vocoder, and whether the voice
    // already held the same files, bytes included, so we left it alone.
    struct Installation {
        std::string id;
        bool unchanged = false;
    };

    // Installs the voice. Without replace, a voice that holds the same files as the installed one of its id is left
    // alone, and a different one is refused.
    Installation importVoice(const std::filesystem::path& source, bool replace);
    // Starts the download; voice.list shows its progress and any error under downloads.
    void install(const std::string& key, const std::string& name, const QUrl& url, const std::string& sha256,
                 bool replace);
    // Starts the download of the vocoder voice names, keyed by the vocoder's name; voice.list shows its progress.
    // Returns that key.
    std::string installVocoder(const Voice& voice);
    // The voice id or vocoder name a finished download installed, which we forget once read, or AppError with what
    // went wrong.
    Installation installedBy(const std::string& key);
    // Stops a download or its extraction, or forgets a failed one.
    void cancel(const std::string& key);
    void remove(const std::string& id);

signals:
    void changed();
    // The voices or vocoders on disk changed, so a singer opened before may sing differently now.
    void installedChanged();

private:
    struct FailedDownload {
        std::string name;
        std::string error;
    };

    friend class VoiceDownload;
    Installation place(const Voice& staged, bool replace);
    void placeVocoder(const std::filesystem::path& staged, const std::string& name);
    void download(const std::string& key, std::unique_ptr<VoiceDownload> started);
    void finish(const std::string& key, Installation installed);
    void fail(const std::string& key, FailedDownload failed);
    void forget(const std::string& key);
    void createFolder() const;

    std::filesystem::path folder_;
    std::vector<VocoderDownload> vocoders_;
    QNetworkAccessManager network_;
    VoiceCatalog catalog_;
    std::vector<Voice> voices_;
    std::map<std::string, std::unique_ptr<VoiceDownload>> downloads_;
    std::map<std::string, FailedDownload> failed_;
    std::map<std::string, Installation> installed_;
};

// Registers the voices.openUtauIndex setting, voice.list, voice.import, voice.importFolder, voice.install,
// voice.installVocoder, voice.cancel, voice.remove, voice.terms, voice.catalog, voice.openPage and voice.open over the
// voices in folder, and the "voices" state.
std::unique_ptr<Voices> registerVoices(Registry& registry, Nav& nav, std::filesystem::path folder,
                                       const QUrl& indexUrl = QUrl(kOpenUtauIndexUrl),
                                       std::vector<VocoderDownload> vocoders = communityVocoders());

}  // namespace emerick::app
