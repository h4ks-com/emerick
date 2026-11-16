#pragma once

#include "emerick/drummer/library.hpp"

inline const emerick::drummer::Library& shippedLibrary() {
    static const emerick::drummer::Library library = emerick::drummer::loadLibrary(EMERICK_DRUMMER_LIBRARY);
    return library;
}
