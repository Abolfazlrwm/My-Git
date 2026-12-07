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

void check_destinations(const fs::path& root, const std::map<std::string, std::string>& current,
                        const std::map<std::string, std::string>& incoming)
{
    for (const auto& item : incoming)
    {
        const fs::path relative(item.first);
        if (relative.empty() || relative.has_root_path())
            throw std::runtime_error("expected a repository-relative file name");
        auto path = root;
        for (const auto& component : relative.parent_path())
        {
            if (component == "..")
                throw std::runtime_error("expected a repository-relative file name");
            path /= component;
            const auto status = fs::symlink_status(path);
            if (fs::exists(status) && !fs::is_directory(status))
                throw std::runtime_error("directory obstructed: " + path.string());
        }
        const auto status = fs::symlink_status(root / relative);
        if (fs::exists(status) && (!current.count(item.first) || !fs::is_regular_file(status)))
            throw std::runtime_error("refusing to overwrite existing path: " + item.first);
    }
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
