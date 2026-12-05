#pragma once

#include <onnxruntime_cxx_api.h>

#include <cstdint>
#include <filesystem>
#include <map>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace emerick::vocal {

using Tensors = std::map<std::string, Ort::Value>;

// One ONNX model in a CPU session. Throws SingError naming the model when it cannot load or run.
class OnnxModel {
public:
    explicit OnnxModel(const std::filesystem::path& file);

    [[nodiscard]] bool takes(const std::string& input) const;
    // Runs on the inputs the model takes, leaving out the others, and returns every output by name.
    [[nodiscard]] Tensors run(Tensors inputs);

private:
    std::string name_;
    Ort::Session session_;
    std::vector<std::string> inputs_;
    std::vector<std::string> outputs_;
};

[[nodiscard]] Ort::Value floatTensor(std::span<const float> values, const std::vector<std::int64_t>& shape);
[[nodiscard]] Ort::Value int64Tensor(std::span<const std::int64_t> values, const std::vector<std::int64_t>& shape);
[[nodiscard]] Ort::Value boolTensor(std::span<const std::uint8_t> values, const std::vector<std::int64_t>& shape);
// A tensor of one row, shaped [1, n].
[[nodiscard]] Ort::Value rowOf(std::span<const float> values);
[[nodiscard]] Ort::Value rowOf(std::span<const std::int64_t> values);
[[nodiscard]] Ort::Value boolRowOf(std::span<const std::uint8_t> values);

[[nodiscard]] std::vector<float> floatsOf(const Ort::Value& tensor);
[[nodiscard]] std::vector<std::int64_t> shapeOf(const Ort::Value& tensor);

// The output named name, or SingError naming the model that left it out.
[[nodiscard]] Ort::Value takeOutput(Tensors& outputs, const std::string& name, const std::string& model);

}  // namespace emerick::vocal
