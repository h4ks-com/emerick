#pragma once

#include <cfenv>

namespace emerick::engine {

// Realtime: makes this thread treat denormal floats as zero, which keeps decaying signals from slowing the CPU.
void flushDenormalsToZero();

// Flushes denormals on this thread while it lives, then puts the floating point mode back.
class FlushedDenormals {
public:
    FlushedDenormals() {
        std::fegetenv(&saved_);
        flushDenormalsToZero();
    }
    ~FlushedDenormals() { std::fesetenv(&saved_); }
    FlushedDenormals(const FlushedDenormals&) = delete;
    FlushedDenormals& operator=(const FlushedDenormals&) = delete;
    FlushedDenormals(FlushedDenormals&&) = delete;
    FlushedDenormals& operator=(FlushedDenormals&&) = delete;

private:
    std::fenv_t saved_{};
};

}  // namespace emerick::engine
