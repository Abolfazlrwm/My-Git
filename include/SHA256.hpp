#ifndef SHA256_HPP
#define SHA256_HPP

#include <cstdint>
#include <string>

namespace hashing
{
    // FIPS 180-4, implemented by hand so the project stays dependency-free.
    // Returns the 64-character lowercase hex digest.
    std::string sha256_hex(const std::string &input);
}

#endif
