#pragma once

#include <filesystem>
#include <map>
#include <string>

namespace storage {
// Unlike optional config reads, a missing required file is not empty content.
std::string read(const std::filesystem::path& path);
void write(const std::filesystem::path& path, const std::string& bytes);
// Check target paths before any worktree writes. New entries must not hide
// existing files, and directories along the route must not be symlinks.
void check_destinations(const std::filesystem::path& root,
                        const std::map<std::string, std::string>& current,
                        const std::map<std::string, std::string>& incoming);
// Publish a complete file or leave its previous value in place. The sibling
// lock directory is acquired exclusively; never remove another writer's lock.
void replace(const std::filesystem::path& path, const std::string& bytes);
}  // namespace storage
