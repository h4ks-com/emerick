#pragma once

#include <filesystem>
#include <optional>
#include <rapidyaml.v0.16.0.singlehdr.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace emerick::vocal {

// The whole file, or SingError naming it.
[[nodiscard]] std::string readFile(const std::filesystem::path& file);

// Parses yaml in place, so the tree points into it; throws SingError naming source when it does not parse.
[[nodiscard]] ryml::Tree parseYaml(std::string& yaml, std::string_view source);

[[nodiscard]] std::string textOf(ryml::ConstNodeRef node);
// The value of key in a map node, or nothing when node is no map, has no key or holds no plain value under it.
[[nodiscard]] std::optional<std::string> scalarAt(ryml::ConstNodeRef map, std::string_view key);
// The child of a map node under key, or an invalid node.
[[nodiscard]] ryml::ConstNodeRef childAt(ryml::ConstNodeRef map, std::string_view key);
// The plain values of the sequence under key in a map node.
[[nodiscard]] std::vector<std::string> scalarsAt(ryml::ConstNodeRef map, std::string_view key);

}  // namespace emerick::vocal
