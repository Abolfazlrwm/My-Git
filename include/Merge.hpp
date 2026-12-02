#ifndef MERGE_HPP
#define MERGE_HPP

#include <string>
#include <vector>

namespace merging
{
    // the outcome of a textual three-way merge of one file
    struct MergeResult
    {
        bool clean = false; // false leaves git-style conflict markers in text
        std::string text;
    };

    // diff3-style merge of one file: `base` is the common ancestor,
    // `ours` and `theirs` the two edited versions. Edits in separated
    // regions of the file combine automatically; edits that touch produce
    // a `<<<<<<< ours_label ... ======= ... >>>>>>> theirs_label` block
    // around each conflicting cluster, and the surrounding lines stay
    // merged. Identical edits on both sides apply once, not twice.
    MergeResult three_way(const std::string &base, const std::string &ours,
                          const std::string &theirs,
                          const std::string &ours_label,
                          const std::string &theirs_label);
}

#endif
