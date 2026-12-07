#ifndef SHA256_HPP
#define SHA256_HPP

#include <cstdint>
#include <iosfwd>
#include <string>

namespace hashing
{
    // FIPS 180-4, implemented by hand so the project stays dependency-free.
    // Returns the 64-character lowercase hex digest.
    std::string sha256_hex(const std::string &input);
    std::string sha256_hex(std::istream &input);
}

#endif
