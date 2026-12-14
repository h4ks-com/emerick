#include <QDesktopServices>
#include <QUrl>
#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "emerick/app/core_actions.hpp"
#include "emerick/app/event_wait.hpp"
#include "emerick/app/params.hpp"
#include "emerick/app/voices.hpp"

namespace emerick::app {

namespace {

constexpr std::chrono::hours kInstallWait{3};
constexpr std::chrono::minutes kCatalogWait{2};

Json schemaOf(const std::vector<std::string>& required, Json properties) {
    return {{"required", required}, {"properties", std::move(properties)}};
}

Json replaceSchema() { return {{"type", "boolean"}, {"description", "replace an installed voice with the same id"}}; }

Json voiceSchema() { return {{"type", "string"}, {"description", "the voice id"}}; }

void checkChangesAllowed(const Registry& registry) {
    if (!registry.limits().voiceInstall) {
        throw AppError(
            "this service run refuses to install or remove voices; start it with EMERICK_VOICE_INSTALL=1 or "
            "install them with --install-voice");
    }
}

Json imported(const Voices& voices, const Voices::Installation& installation) {
    const Voice& voice = voices.find(installation.id);
    Json result = voices.voiceState(voice);
    result["message"] = installation.unchanged ? voice.name + " is installed already" : "Installed " + voice.name;
    return result;
}

void loadCatalog(VoiceCatalog& catalog) {
    catalog.fetch();
    processEventsUntil([&] { return !catalog.fetching(); }, kCatalogWait);
}

// A local file goes through the agent read root, as a path to voice.import does.
QUrl downloadUrl(const Registry& registry, const std::string& given) {
    QUrl url(qs(given));
    if (url.scheme() == "https" || url.scheme() == "http") {
        return url;
    }
    if (url.isLocalFile()) {
        return QUrl::fromLocalFile(
            qs(registry.checkedPath(url.toLocalFile().toStdString(), PathAccess::Read).string()));
    }
    throw AppError("download a voice from an http, https or file url, not " + given);
}

Voices::Installation waitForInstall(Voices& voices, const std::string& key) {
    if (!processEventsUntil([&] { return !voices.busy(key); }, kInstallWait)) {
        throw AppError(key + " is still downloading after " + std::to_string(kInstallWait.count()) + " h");
    }
    return voices.installedBy(key);
}

Action importAction(Registry& registry, Voices& voices, FileDialog dialog) {
    const bool folder = dialog.mode == FileDialogMode::Folder;
    return {.id = folder ? "voice.importFolder" : "voice.import",
            .title = folder ? "Import voice folder" : "Import voice",
            .description =
                "Installs a UTAU or DiffSinger voicebank from a local .zip or folder, such as one "
                "downloaded by hand, under an id made from its name.",
            .aliases = {"add voicebank", "install utau", "install diffsinger"},
            .category = "Voices",
            .schema = schemaOf({"path"}, {{"path", {{"type", "string"}, {"description", "a .zip or a folder"}}},
                                          {"replace", replaceSchema()}}),
            .run =
                [&registry, &voices](const Json& params) {
                    checkChangesAllowed(registry);
                    return imported(voices, voices.importVoice(registry.checkedPath(param<std::string>(params, "path"),
                                                                                    PathAccess::Read),
                                                               optionalParam<bool>(params, "replace").value_or(false)));
                },
            .dialog = std::move(dialog),
            .display = ResultDisplay::dialog};
}

}  // namespace

std::unique_ptr<Voices> registerVoices(Registry& registry, Nav& nav, std::filesystem::path folder, const QUrl& indexUrl,
                                       std::vector<VocoderDownload> vocoders) {
    addSettingsSection(registry, nav, {.key = "voices", .title = "Voices"});
    registry.addSetting({.id = kOpenUtauIndexSetting,
                         .title = "Use OpenUtau's voicebank index",
                         .aliases = {"openutau", "svs index", "voicebank index"},
                         .category = "Settings / Voices",
                         .type = SettingType::Boolean,
                         .defaultValue = false,
                         .hint = "Turn on to list and install the singers of OpenUtau's public index from the "
                                 "voices dialog",
                         .location = "settings.voices"});
    auto voices = std::make_unique<Voices>(registry, std::move(folder), indexUrl, std::move(vocoders));
    Voices& owned = *voices;
    registry.addStateProvider("voices", [&owned] { return owned.listJson(); });
    registry.addAction({.id = "voice.list",
                        .title = "List voices",
                        .description = "Lists the installed singing voicebanks {kind (utau or diffsinger), id, name, "
                                       "author, image, terms, folder, vocoder}, where terms is the voicebank's "
                                       "readme and vocoder {name, installed, installable, terms} is the vocoder a "
                                       "DiffSinger voice sings through, and the downloads in progress or failed.",
                        .aliases = {"voicebanks", "singers", "installed voices"},
                        .category = "Voices",
                        .run = [&owned](const Json&) {
                            owned.rescan();
                            return owned.listJson();
                        }});
    registry.addAction(
        importAction(registry, owned,
                     FileDialog{.param = "path", .mode = FileDialogMode::Open, .nameFilter = "Voicebanks (*.zip)"}));
    registry.addAction(importAction(registry, owned, FileDialog{.param = "path", .mode = FileDialogMode::Folder}));
    registry.addAction(
        {.id = "voice.install",
         .title = "Install voice",
         .description = "Downloads a voicebank .zip from url, or the singer of OpenUtau's index with that id, checks "
                        "its sha256 when given and imports it. It returns while the download runs unless wait is "
                        "true; voice.list shows the progress.",
         .aliases = {"download voice", "download voicebank"},
         .category = "Voices",
         .schema =
             schemaOf({}, {{"url", {{"type", "string"}}},
                           {"singer", {{"type", "string"}, {"description", "a singer id from voice.catalog"}}},
                           {"sha256", {{"type", "string"}}},
                           {"replace", replaceSchema()},
                           {"wait", {{"type", "boolean"}, {"description", "return once the voice is installed"}}}}),
         .run = [&registry, &owned](const Json& params) {
             checkChangesAllowed(registry);
             const std::optional<std::string> url = optionalParam<std::string>(params, "url");
             const std::optional<std::string> singerId = optionalParam<std::string>(params, "singer");
             if (url.has_value() == singerId.has_value()) {
                 throw AppError("pass either url or singer");
             }
             std::string key = url.value_or("");
             std::string name = QUrl(qs(key)).fileName().toStdString();
             std::string fileUrl = key;
             if (singerId) {
                 VoiceCatalog& catalog = owned.catalog();
                 if (!catalog.enabled()) {
                     throw AppError(std::string{"installing a singer needs the index: "} +
                                    catalog.json().at("message").get<std::string>());
                 }
                 loadCatalog(catalog);
                 const Singer& singer = catalog.find(*singerId);
                 if (singer.fileUrl.empty()) {
                     throw AppError(singer.name + " has no direct download; download it from " +
                                    (singer.page.empty() ? singer.homepage : singer.page) +
                                    " and import it with voice.import");
                 }
                 key = singer.id;
                 name = singer.name;
                 fileUrl = singer.fileUrl;
             }
             owned.install(key, name.empty() ? "voice" : name, downloadUrl(registry, fileUrl),
                           optionalParam<std::string>(params, "sha256").value_or(""),
                           optionalParam<bool>(params, "replace").value_or(false));
             if (optionalParam<bool>(params, "wait").value_or(false)) {
                 return imported(owned, waitForInstall(owned, key));
             }
             return owned.listJson();
         }});
    registry.addAction(
        {.id = "voice.installVocoder",
         .title = "Install vocoder",
         .description = "Downloads the vocoder a DiffSinger voice sings through, keyed by the vocoder's name in "
                        "voice.list's downloads. Show the user the vocoder's terms from voice.list first. It returns "
                        "while the download runs unless wait is true.",
         .aliases = {"download vocoder", "diffsinger vocoder"},
         .category = "Voices",
         .schema =
             schemaOf({"voice"}, {{"voice", voiceSchema()},
                                  {"wait", {{"type", "boolean"}, {"description", "return once it is installed"}}}}),
         .run = [&registry, &owned](const Json& params) {
             checkChangesAllowed(registry);
             const auto id = param<std::string>(params, "voice");
             const std::string key = owned.installVocoder(owned.find(id));
             if (!optionalParam<bool>(params, "wait").value_or(false)) {
                 return owned.listJson();
             }
             const std::string vocoder = waitForInstall(owned, key).id;
             Json result = owned.voiceState(owned.find(id));
             result["message"] = "Installed the vocoder " + vocoder;
             return result;
         }});
    registry.addAction(
        {.id = "voice.cancel",
         .title = "Cancel voice download",
         .description = "Stops a voice download, or clears a failed one, by its id in voice.list's downloads.",
         .category = "Voices",
         .schema = schemaOf({"download"}, {{"download", {{"type", "string"}}}}),
         .run = [&owned](const Json& params) {
             owned.cancel(param<std::string>(params, "download"));
             return owned.listJson();
         }});
    registry.addAction({.id = "voice.remove",
                        .title = "Remove voice",
                        .description = "Deletes an installed voice's files; pass confirm: true.",
                        .aliases = {"delete voice", "uninstall voicebank"},
                        .category = "Voices",
                        .schema = schemaOf({"voice"}, {{"voice", voiceSchema()}, {"confirm", {{"type", "boolean"}}}}),
                        .run = [&registry, &owned](const Json& params) {
                            checkChangesAllowed(registry);
                            const Voice& voice = owned.find(param<std::string>(params, "voice"));
                            if (!optionalParam<bool>(params, "confirm").value_or(false)) {
                                throw AppError("pass confirm: true to delete the files of " + voice.name);
                            }
                            owned.remove(voice.id);
                            return owned.listJson();
                        }});
    registry.addAction({.id = "voice.terms",
                        .title = "Read voice terms",
                        .description = "Returns the readme of an installed voice, where its author sets its terms "
                                       "of use.",
                        .aliases = {"voice license", "voicebank readme"},
                        .category = "Voices",
                        .schema = schemaOf({"voice"}, {{"voice", voiceSchema()}}),
                        .run = [&owned](const Json& params) {
                            const Voice& voice = owned.find(param<std::string>(params, "voice"));
                            return Json{{"id", voice.id}, {"name", voice.name}, {"terms", voice.terms}};
                        }});
    registry.addAction(
        {.id = "voice.catalog",
         .title = "List OpenUtau singers",
         .description = "Lists the singers of OpenUtau's public voicebank index {id, name, kinds, languages, authors, "
                        "homepage, page, fileUrl, installable} while voices.openUtauIndex is on. Only an installable "
                        "singer downloads with voice.install; download the others from their page and import them. "
                        "It waits for the index unless wait is false.",
         .aliases = {"voicebank index", "find singers", "openutau index"},
         .category = "Voices",
         .schema = schemaOf({}, {{"wait", {{"type", "boolean"}}}}),
         .run = [&catalog = owned.catalog()](const Json& params) {
             if (catalog.enabled()) {
                 if (optionalParam<bool>(params, "wait").value_or(true)) {
                     loadCatalog(catalog);
                 } else {
                     catalog.fetch();
                 }
             }
             return catalog.json();
         }});
    registry.addAction({.id = "voice.openPage",
                        .title = "Open singer page",
                        .description = "Opens the download page of a singer of OpenUtau's index in the browser.",
                        .category = "Voices",
                        .schema = schemaOf({"singer"}, {{"singer", {{"type", "string"}}}}),
                        .run =
                            [&catalog = owned.catalog()](const Json& params) {
                                const Singer& singer = catalog.find(param<std::string>(params, "singer"));
                                const std::string page = singer.page.empty() ? singer.homepage : singer.page;
                                QDesktopServices::openUrl(QUrl(qs(page)));
                                return Json{{"page", page}};
                            },
                        .windowOnly = true});
    registry.addAction({.id = "voice.open",
                        .title = "Show voices",
                        .description = "Opens the voices tab of the libraries dialog, where the user imports, "
                                       "downloads and removes singing voicebanks.",
                        .aliases = {"voices", "voicebanks", "singers"},
                        .category = "Voices",
                        .run =
                            [&nav, &owned](const Json&) {
                                owned.rescan();
                                nav.setVoicesShown(true);
                                nav.setLibrariesOpen(true);
                                return owned.listJson();
                            },
                        .menus = {kPluginsMenu},
                        .windowOnly = true});
    return voices;
}

}  // namespace emerick::app
