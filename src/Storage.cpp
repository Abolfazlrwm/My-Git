#include "Storage.hpp"

#include <fstream>
#include <stdexcept>

namespace fs = std::filesystem;

namespace storage
{
std::string read(const fs::path& path)
{
    std::ifstream input(path, std::ios::binary);
    if (!input)
        throw std::runtime_error("cannot open for reading: " + path.string());
    std::string bytes;
    char buffer[16384];
    while (input.read(buffer, sizeof(buffer)))
        bytes.append(buffer, sizeof(buffer));
    if (input.bad() || !input.eof())
        throw std::runtime_error("read failed: " + path.string());
    bytes.append(buffer, static_cast<size_t>(input.gcount()));
    return bytes;
}

void write(const fs::path& path, const std::string& bytes)
{
    std::ofstream output(path, std::ios::binary);
    if (!output && path.has_parent_path())
    {
        fs::create_directories(path.parent_path());
        output.open(path, std::ios::binary);
    }
    output << bytes;
    output.close();
    if (!output)
        throw std::runtime_error("write failed: " + path.string());
}

void replace(const fs::path& path, const std::string& bytes)
{
    fs::path lock = path;
    lock += ".lock";
    if (path.has_parent_path())
        fs::create_directories(path.parent_path());
    if (!fs::create_directory(lock))
        throw std::runtime_error("cannot acquire store lock: " + lock.string());
    const auto temporary = lock / "new";
    try
    {
        write(temporary, bytes);
        fs::rename(temporary, path);
    }
    catch (...)
    {
        std::error_code ignored;
        fs::remove(temporary, ignored);
        fs::remove(lock, ignored);
        throw;
    }
    fs::remove(lock);
}
}
