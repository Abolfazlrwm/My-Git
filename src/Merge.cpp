// The textual half of the three-way merge. Reuses the LCS engine from
// Diff.cpp: each side's edits are expressed as replaced spans of the base
// file, then the two edit sets are walked together. Separated regions
// apply cleanly; touching regions become one conflict cluster each, and
// everything around them stays merged - the same shape of output git's
// default (non-diff3) style prints.
#include "Merge.hpp"
#include "Diff.hpp"

#include <algorithm>
#include <cstddef>
#include <vector>

namespace merging
{
    namespace
    {
        // mirrors Diff.cpp's splitter so line indices agree everywhere
        std::vector<std::string> split_lines(const std::string &text)
        {
            std::vector<std::string> lines;
            std::string current;
            for (char c : text)
            {
                if (c == '\n')
                {
                    lines.push_back(current);
                    current.clear();
                }
                else
                {
                    current.push_back(c);
                }
            }
            if (!current.empty())
                lines.push_back(current);
            return lines;
        }

        // one replaced span of the base file: base[lo,hi) becomes `lines`.
        // An empty span (lo == hi) inserts at that position.
        struct Region
        {
            std::size_t lo = 0;
            std::size_t hi = 0;
            std::vector<std::string> lines;

            bool same_edit(const Region &other) const
            {
                return lo == other.lo && hi == other.hi && lines == other.lines;
            }
        };

        // turn a diff's hunks into edit regions. A hunk carries context on
        // both sides, so it is cut back to its edit cores: every maximal
        // run of non-context ops becomes one region, and a run of context
        // ops between two cores (one or more unchanged base lines) splits
        // them. Two edits with an unchanged line between them therefore
        // never conflict - matching git's adjacency rule.
        std::vector<Region> regions(const std::vector<diffing::Hunk> &hunks)
        {
            std::vector<Region> out;
            for (const diffing::Hunk &h : hunks)
            {
                const std::size_t anchor = h.old_start == 0 ? 0 : h.old_start - 1;
                std::size_t consumed = 0; // base lines consumed so far
                bool in_edit = false;
                Region cur;

                auto flush = [&]()
                {
                    cur.hi = anchor + consumed;
                    out.push_back(cur);
                    in_edit = false;
                };

                for (const std::string &op : h.lines)
                {
                    const char tag = op.empty() ? ' ' : op[0];
                    if (tag == ' ')
                    {
                        if (in_edit)
                            flush();
                        ++consumed; // context consumes a base line
                    }
                    else
                    {
                        if (!in_edit)
                        {
                            cur = Region{};
                            cur.lo = anchor + consumed;
                            in_edit = true;
                        }
                        if (tag == '-')
                            ++consumed; // deletes a base line
                        else
                            cur.lines.push_back(op.substr(1));
                    }
                }
                if (in_edit)
                    flush();
            }
            return out;
        }
    }

    MergeResult three_way(const std::string &base, const std::string &ours,
                          const std::string &theirs,
                          const std::string &ours_label,
                          const std::string &theirs_label)
    {
        MergeResult result;
        const std::vector<std::string> b = split_lines(base);
        const std::vector<std::string> o = split_lines(ours);
        const std::vector<std::string> t = split_lines(theirs);

        // same budget the diff enforces: past it, refuse to guess and hand
        // both versions back as one whole-file conflict
        if (b.size() * o.size() > 16'000'000 || b.size() * t.size() > 16'000'000)
        {
            result.clean = false;
            result.text = "<<<<<<< " + ours_label + "\n" + ours + "\n=======\n" +
                          theirs + "\n>>>>>>> " + theirs_label + "\n";
            return result;
        }

        const std::vector<Region> ra = regions(diffing::hunks(base, ours));
        const std::vector<Region> rt = regions(diffing::hunks(base, theirs));

        std::string out;
        bool clean = true;
        std::size_t bp = 0;  // base lines copied so far
        std::size_t pa = 0;  // next ours region
        std::size_t pt = 0;  // next theirs region

        auto emit_base = [&](std::size_t until)
        {
            for (std::size_t k = bp; k < until; ++k)
            {
                out += b[k];
                out += '\n';
            }
            bp = until;
        };

        auto emit_lines = [&](const std::vector<std::string> &lines)
        {
            for (const std::string &l : lines)
            {
                out += l;
                out += '\n';
            }
        };

        auto emit_conflict = [&](const Region &r, const Region &s)
        {
            emit_base(std::min(r.lo, s.lo));
            out += "<<<<<<< " + ours_label + "\n";
            emit_lines(r.lines);
            out += "=======\n";
            emit_lines(s.lines);
            out += ">>>>>>> " + theirs_label + "\n";
            bp = std::max(r.hi, s.hi);
            clean = false;
        };

        while (pa < ra.size() || pt < rt.size())
        {
            const bool ours_first = pt >= rt.size() ||
                                    (pa < ra.size() && ra[pa].lo < rt[pt].lo);
            if (ours_first)
            {
                const Region &r = ra[pa];
                // their next region must start strictly past ours' last
                // base line, or the two edits touch
                if (pt < rt.size() && rt[pt].lo <= r.hi)
                {
                    emit_conflict(r, rt[pt]);
                    ++pa;
                    ++pt;
                }
                else
                {
                    emit_base(r.lo);
                    emit_lines(r.lines);
                    bp = r.hi;
                    ++pa;
                }
            }
            else
            {
                const Region &s = rt[pt];
                if (pa < ra.size() && ra[pa].same_edit(s))
                {
                    // both sides made the identical edit: apply it once
                    emit_base(s.lo);
                    emit_lines(s.lines);
                    bp = s.hi;
                    ++pa;
                    ++pt;
                }
                else if (pa < ra.size() && ra[pa].lo <= s.hi)
                {
                    emit_conflict(ra[pa], s);
                    ++pa;
                    ++pt;
                }
                else
                {
                    emit_base(s.lo);
                    emit_lines(s.lines);
                    bp = s.hi;
                    ++pt;
                }
            }
        }
        emit_base(b.size());

        // preserve the "no trailing newline" convention when both sides
        // lack one; otherwise the merged text ends with a newline
        const bool both_bare =
            !ours.empty() && ours.back() != '\n' &&
            !theirs.empty() && theirs.back() != '\n';
        if (both_bare && !out.empty() && out.back() == '\n')
            out.pop_back();

        result.clean = clean;
        result.text = out;
        return result;
    }
}
