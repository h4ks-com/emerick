#include "onnx_model.hpp"

#include <algorithm>
#include <ranges>

#include "emerick/vocal/singer.hpp"

namespace emerick::vocal {

namespace {

Ort::Env& environment() {
    static Ort::Env env(ORT_LOGGING_LEVEL_ERROR, "emerick");
    return env;
}

Ort::Session openSession(const std::filesystem::path& file) {
    try {
        Ort::SessionOptions options;
        options.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
        return {environment(), file.c_str(), options};
    } catch (const Ort::Exception& failed) {
        throw SingError("cannot load the model " + file.string() + ": " + failed.what());
    }
}

template <typename Value>
Ort::Value tensorOf(std::span<const Value> values, const std::vector<std::int64_t>& shape) {
    Ort::AllocatorWithDefaultOptions allocator;
    Ort::Value tensor = Ort::Value::CreateTensor<Value>(allocator, shape.data(), shape.size());
    std::ranges::copy(values, tensor.GetTensorMutableData<Value>());
    return tensor;
}

std::vector<std::int64_t> rowShape(std::size_t size) { return {1, static_cast<std::int64_t>(size)}; }

}  // namespace

OnnxModel::OnnxModel(const std::filesystem::path& file) : name_(file.filename().string()), session_(openSession(file)) {
    Ort::AllocatorWithDefaultOptions allocator;
    for (std::size_t index = 0; index < session_.GetInputCount(); ++index) {
        inputs_.emplace_back(session_.GetInputNameAllocated(index, allocator).get());
    }
    for (std::size_t index = 0; index < session_.GetOutputCount(); ++index) {
        outputs_.emplace_back(session_.GetOutputNameAllocated(index, allocator).get());
    }
}

bool OnnxModel::takes(const std::string& input) const { return std::ranges::contains(inputs_, input); }

Tensors OnnxModel::run(Tensors inputs) {
    std::vector<const char*> names;
    std::vector<Ort::Value> values;
    for (auto& [name, value] : inputs) {
        if (takes(name)) {
            names.push_back(name.c_str());
            values.push_back(std::move(value));
        }
    }
    const auto outputNames = outputs_ | std::views::transform(&std::string::c_str) | std::ranges::to<std::vector>();
    try {
        std::vector<Ort::Value> results = session_.Run(Ort::RunOptions{nullptr}, names.data(), values.data(),
                                                       values.size(), outputNames.data(), outputNames.size());
        Tensors outputs;
        for (std::size_t index = 0; index < results.size(); ++index) {
            outputs.emplace(outputs_[index], std::move(results[index]));
        }
        return outputs;
    } catch (const Ort::Exception& failed) {
        throw SingError("the model " + name_ + " failed: " + failed.what());
    }
}

Ort::Value floatTensor(std::span<const float> values, const std::vector<std::int64_t>& shape) {
    return tensorOf(values, shape);
}

Ort::Value int64Tensor(std::span<const std::int64_t> values, const std::vector<std::int64_t>& shape) {
    return tensorOf(values, shape);
}

Ort::Value boolTensor(std::span<const std::uint8_t> values, const std::vector<std::int64_t>& shape) {
    Ort::AllocatorWithDefaultOptions allocator;
    Ort::Value tensor = Ort::Value::CreateTensor<bool>(allocator, shape.data(), shape.size());
    std::ranges::transform(values, tensor.GetTensorMutableData<bool>(), [](std::uint8_t value) { return value != 0; });
    return tensor;
}

Ort::Value rowOf(std::span<const float> values) { return floatTensor(values, rowShape(values.size())); }

Ort::Value rowOf(std::span<const std::int64_t> values) { return int64Tensor(values, rowShape(values.size())); }

Ort::Value boolRowOf(std::span<const std::uint8_t> values) { return boolTensor(values, rowShape(values.size())); }

std::vector<float> floatsOf(const Ort::Value& tensor) {
    const auto count = tensor.GetTensorTypeAndShapeInfo().GetElementCount();
    const auto* data = tensor.GetTensorData<float>();
    return {data, data + count};
}

std::vector<std::int64_t> shapeOf(const Ort::Value& tensor) { return tensor.GetTensorTypeAndShapeInfo().GetShape(); }

Ort::Value takeOutput(Tensors& outputs, const std::string& name, const std::string& model) {
    auto found = outputs.extract(name);
    if (!found) {
        throw SingError("the " + model + " model gives no " + name);
    }
    return std::move(found.mapped());
}

}  // namespace emerick::vocal
