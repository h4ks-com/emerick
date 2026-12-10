#include <filesystem>
#include <memory>

#include "emerick/app/voicebank.hpp"
#include "emerick/vocal/diffsinger_singer.hpp"
#include "emerick/vocal/plugin.hpp"
#include "emerick/vocal/utau_singer.hpp"

namespace emerick::vocal {

SingerFactory installedSingers(const std::filesystem::path& voicesFolder) {
    return [vocoders = app::vocoderFolder(voicesFolder)](const app::Voice& voice) -> std::unique_ptr<Singer> {
        switch (voice.kind) {
            case app::VoiceKind::Utau:
                return openUtauSinger(voice.folder);
            case app::VoiceKind::DiffSinger:
                return openDiffSinger(voice.folder, vocoders, voice.bank);
        }
        throw SingError(voice.name + " is a kind of voice Emerick cannot sing");
    };
}

}  // namespace emerick::vocal
