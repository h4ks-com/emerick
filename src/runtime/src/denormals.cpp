#include "denormals.hpp"

#include <cstdint>

#ifdef __x86_64__
#include <xmmintrin.h>
#endif

namespace emerick::engine {

void flushDenormalsToZero() {
#ifdef __aarch64__
    constexpr std::uint64_t kFlushToZero = std::uint64_t{1} << 24;
    std::uint64_t control = 0;
    asm volatile("mrs %0, fpcr" : "=r"(control));
    asm volatile("msr fpcr, %0" : : "r"(control | kFlushToZero));
#elifdef __x86_64__
    constexpr unsigned kFlushToZeroAndDenormalsAreZero = 0x8040;
    _mm_setcsr(_mm_getcsr() | kFlushToZeroAndDenormalsAreZero);
#endif
}

}  // namespace emerick::engine
