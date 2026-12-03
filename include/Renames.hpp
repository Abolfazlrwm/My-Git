#ifndef RENAMES_HPP
#define RENAMES_HPP

#include <string>
#include <utility>
#include <vector>

namespace renaming
{
    // one detected rename: `from` disappeared between the two snapshots,
    // `to` appeared, and the two contents are line-similar enough that the
    // new path reads as the old file's new name
    struct Pair
    {
        std::string from;
        std::string to;
    };

    // detect renames between two snapshots. `removed` lists the paths that
    // vanished (with their old content), `added` the paths that appeared
    // (with their new content) - the caller materializes only those
    // candidates, so a merge costs no extra reads for untouched files.
    //
    // Scoring follows git's similarity idea: 200 * common / (lines_a +
    // lines_b) over the line-level LCS, identical contents score a flat
    // 100, and a pair needs at least 50 to count (git's default similarity
    // index). Pairing is greedy and one-to-one: the strongest candidate
    // wins, no path is claimed twice. Past the same 16M-cell ceiling the
    // diff engine uses, only exact copies pair - big files degrade to "not
    // a rename" instead of producing a wild guess.
    std::vector<Pair> detect(
        const std::vector<std::pair<std::string, std::string>> &removed,
        const std::vector<std::pair<std::string, std::string>> &added);
}

#endif
