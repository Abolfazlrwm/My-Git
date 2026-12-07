#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <stdexcept>

#include "MyGit.hpp"
#include "SHA256.hpp"

namespace fs = std::filesystem;

std::string Commit::compute_id() const {
    std::ostringstream record;
    record << parent_id << second_parent_id << message << timestamp;
    for (const auto& item : files) record << item.first << item.second;
    return hashing::sha256_hex(record.str());
}

namespace {
std::set<std::string> inventory(const fs::path& directory) {
    if (!fs::is_directory(fs::symlink_status(directory)))
        throw std::runtime_error("missing or invalid store directory: " + directory.string());
    std::set<std::string> ids;
    for (const auto& entry : fs::directory_iterator(directory)) {
        const auto id = entry.path().filename().string();
        if (!looks_like_commit_id(id) || !fs::is_regular_file(entry.symlink_status()))
            throw std::runtime_error("unexpected store entry: " + entry.path().string());
        ids.insert(id);
    }
    return ids;
}
}  // namespace

bool MyGit::verify_store() {
    if (!repo_exists())
        throw std::runtime_error("not a MyGit repository");
    const auto objects = inventory(objects_dir);
    const auto commits = inventory(commits_dir);
    for (const auto& id : objects) {
        std::ifstream input(fs::path(objects_dir) / id, std::ios::binary);
        if (!input)
            throw std::runtime_error("cannot read object: " + id);
        if (hashing::sha256_hex(input) != id)
            throw std::runtime_error("object checksum mismatch: " + id);
    }
    for (const auto& id : commits) {
        const auto record = load_commit_object(id);
        if (record.compute_id() != id)
            throw std::runtime_error("commit checksum mismatch: " + id);
        for (const auto& parent : {record.parent_id, record.second_parent_id})
            if (!parent.empty() && !commits.count(parent))
                throw std::runtime_error("commit " + id + " references missing parent " + parent);
        for (const auto& item : record.files)
            if (!objects.count(item.second))
                throw std::runtime_error("commit " + id + " references missing object " +
                                         item.second);
    }
    std::cout << "Verified " << objects.size() << " object(s) and " << commits.size()
              << " commit(s)." << std::endl;
    return true;
}
