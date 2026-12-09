#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>

#include "emerick/model/document.hpp"

namespace emerick::model {

// Format 2 added markers, format 3 track pan, fade shapes and fade curves, format 4 buses, sends and output buses,
// format 5 MIDI notes apart from the other MIDI events, format 6 automation, format 7 insert effects, format 8 clip
// mute and track record delay, format 9 the cycle, format 10 track instruments with their state in base64 and format 11
// MIDI clip loops, format 12 plugin formats and plugin inserts and format 13 marker lengths, part roles, part
// triggers and part follow actions, so older projects load with no markers, centered tracks, linear fades, no sends,
// notes gathered from events, no automation in Read mode, no inserts, every clip playing, no record delay, no cycle, no
// instruments, no loops, every plugin as a CLAP plugin and every marker as a point.
inline constexpr int kFormatVersion = 13;

nlohmann::json toJson(const Document& document);
nlohmann::json toJson(const PartTrigger& trigger);
nlohmann::json toJson(const std::vector<PartTrigger>& triggers);
nlohmann::json toJson(const PartFollow& follow);
nlohmann::json toJson(const std::vector<PartFollow>& follows);

// Throws std::runtime_error for an unknown format and nlohmann::json::exception for missing or mistyped fields.
Document documentFromJson(const nlohmann::json& json);

// One insert as the project holds it, which a channel strip preset holds too. insertFromJson throws as
// documentFromJson does.
nlohmann::json insertToJson(const Insert& insert);
Insert insertFromJson(const nlohmann::json& json);

// Writes the JSON beside path and renames it into place, so a failed write keeps the file that was there. Throws
// std::runtime_error when the file cannot be written.
void writeJsonFile(const nlohmann::json& json, const std::filesystem::path& path);

// A project is a folder holding project.json; audio files live in <folder>/audio/ and clips reference them relatively.
// Both throw std::runtime_error when the file cannot be read or written.
void saveProject(const Document& document, const std::filesystem::path& folder);
Document loadProject(const std::filesystem::path& folder);

}  // namespace emerick::model
