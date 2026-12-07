#pragma once

#include <filesystem>
#include <string>

namespace storage
{
// Unlike optional config reads, a missing required file is not empty content.
std::string read(const std::filesystem::path& path);
void write(const std::filesystem::path& path, const std::string& bytes);
// Publish a complete file or leave its previous value in place. The sibling
// lock directory is acquired exclusively; never remove another writer's lock.
void replace(const std::filesystem::path& path, const std::string& bytes);
}
