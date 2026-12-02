#ifndef MYGIT_BLAME_HPP
#define MYGIT_BLAME_HPP

#include "MyGit.hpp"

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

// blame: for every line of a file, the newest commit whose version of the
// file contains that line. The engine is store-agnostic - it reads commit
// records and blobs through the two callbacks, so it can be reasoned about
// (and extended) without touching the repository class, the same split the
// diffing and merging engines use.
namespace blaming
{
    // reads one object from the store by hash; missing objects come back
    // as an empty string
    using BlobFn = std::function<std::string(const std::string &)>;

    // loads a commit record by id; unknown ids come back as an empty Commit
    using CommitFn = std::function<Commit(const std::string &)>;

    struct Line
    {
        std::string commit_id;  // full id of the commit that last touched it
        std::string timestamp;  // that commit's ISO timestamp
        std::string text;       // the line itself, newline stripped
    };

    // attribute every line of `path` as of commit `head`, walking the whole
    // history reachable from it. `head.files` must contain `path` (the
    // command layer checks; the engine stays defensive anyway).
    std::vector<Line> blame(const Commit &head, const std::string &path,
                            const BlobFn &blob_text, const CommitFn &load_commit);
}

#endif
