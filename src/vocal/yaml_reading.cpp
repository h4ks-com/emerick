#include "yaml_reading.hpp"

#include <fstream>
#include <iterator>

#include "emerick/vocal/singer.hpp"

namespace emerick::vocal {

std::string readFile(const std::filesystem::path& file) {
    std::ifstream stream(file, std::ios::binary);
    if (!stream) {
        throw SingError("cannot read " + file.string());
    }
    return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}

ryml::Tree parseYaml(std::string& yaml, std::string_view source) {
    try {
        return ryml::parse_in_place(ryml::substr(yaml.data(), yaml.size()));
    } catch (const ryml::ExceptionBasic& failed) {
        throw SingError(std::string{source} + " is no valid YAML: " + failed.what());
    }
}

std::string textOf(ryml::ConstNodeRef node) {
    const ryml::csubstr value = node.val();
    return value.str == nullptr ? std::string{} : std::string(value.str, value.len);
}

ryml::ConstNodeRef childAt(ryml::ConstNodeRef map, std::string_view key) {
    if (!map.readable() || !map.is_map()) {
        return {};
    }
    return map.find_child(ryml::csubstr(key.data(), key.size()));
}

std::optional<std::string> scalarAt(ryml::ConstNodeRef map, std::string_view key) {
    const ryml::ConstNodeRef child = childAt(map, key);
    if (!child.readable() || !child.has_val()) {
        return std::nullopt;
    }
    return textOf(child);
}

std::vector<std::string> scalarsAt(ryml::ConstNodeRef map, std::string_view key) {
    const ryml::ConstNodeRef sequence = childAt(map, key);
    if (!sequence.readable() || !sequence.is_seq()) {
        return {};
    }
    std::vector<std::string> values;
    for (const ryml::ConstNodeRef item : sequence.children()) {
        if (item.has_val()) {
            values.push_back(textOf(item));
        }
    }
    return values;
}

}  // namespace emerick::vocal
