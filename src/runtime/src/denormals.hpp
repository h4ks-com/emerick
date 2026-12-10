#pragma once

namespace emerick::engine {

// Realtime: makes this thread treat denormal floats as zero, which keeps decaying signals from slowing the CPU.
void flushDenormalsToZero();

}  // namespace emerick::engine
