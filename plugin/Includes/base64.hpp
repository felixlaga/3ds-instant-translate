#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace tr {

std::string base64Encode(const uint8_t *data, size_t len);

}  // namespace tr
