// The blame engine. Each line of the final file is owed to the newest
// commit whose version of the file still contains it. The walk threads
// "pending" lines from HEAD downward: at every commit, a line-based diff
// against each parent says which lines the parent already carries (those
// keep traveling) and which this commit introduced (those retire here).
// Merge commits are handled for real: a line travels into whichever
// parent carries it - first parent wins a line both sides carry - so a
// branch's edits are credited to the branch's commits, not to the merge
// that brought them over. Only lines no parent carries (conflict
// resolutions, merge-introduced text) belong to the merge commit itself.
#include "Blame.hpp"
#include "Diff.hpp"
#include "Term.hpp"

#include <algorithm>
#include <iomanip>
#include <iostream>
#include <map>
#include <set>
#include <utility>

using namespace std;

namespace blaming
{
    namespace
    {
        // the same splitter Diff.cpp and Merge.cpp use, so line indices
        // agree across diff, merge and blame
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

        // lines still looking for their author: (index inside the commit's
        // own blob, index inside the final file)
        using Pending = std::vector<std::pair<std::size_t, std::size_t>>;

        constexpr std::size_t unmapped = static_cast<std::size_t>(-1);

        // split the pending set of a child commit against one parent:
        // lines the parent already carries go to `to_parent` (re-indexed
        // into the parent's blob), the rest were introduced by the child
        // and land in `owned_by_child`
        void route(const std::string &parent_text,
                   const std::string &child_text,
                   const std::vector<std::string> &child_lines,
                   const Pending &pend,
                   Pending &to_parent,
                   Pending &owned_by_child)
        {
            // identical blobs: the parent carries every line at the same
            // index. split_view would answer an empty op list, and reading
            // that as "nothing is shared" would credit untouched files to
            // whichever commit happens to sit nearest HEAD
            if (parent_text == child_text)
            {
                to_parent = pend;
                return;
            }

            // the same ceiling Diff.cpp enforces: past it the only honest
            // answer is "this commit rewrote the file"
            if (split_lines(parent_text).size() * child_lines.size() > 16'000'000)
            {
                owned_by_child = pend;
                return;
            }

            const std::vector<std::string> ops =
                diffing::split_view(parent_text, child_text);

            // for every child line: which parent line is it, if any
            std::vector<std::size_t> map_to_parent(child_lines.size(), unmapped);
            std::size_t o = 0, n = 0;
            for (const std::string &op : ops)
            {
                const char tag = op.empty() ? ' ' : op[0];
                if (tag == ' ')
                {
                    map_to_parent[n] = o;
                    ++o;
                    ++n;
                }
                else if (tag == '-')
                {
                    ++o;
                }
                else if (tag == '+')
                {
                    ++n;
                }
                // any other shape cannot come out of split_view below the
                // size guard; leaving those lines unmapped degrades them to
                // "introduced here", which stays honest
            }

            for (const auto &item : pend)
            {
                if (item.first < map_to_parent.size() &&
                    map_to_parent[item.first] != unmapped)
                    to_parent.push_back({map_to_parent[item.first], item.second});
                else
                    owned_by_child.push_back(item);
            }
        }
    }

    std::vector<Line> blame(const Commit &head, const std::string &path,
                            const BlobFn &blob_text, const CommitFn &load_commit)
    {
        std::vector<Line> out;
        auto final_blob = head.files.find(path);
        if (final_blob == head.files.end())
            return out; // the command layer checks; stay safe anyway

        const std::vector<std::string> final_lines =
            split_lines(blob_text(final_blob->second));
        out.assign(final_lines.size(), Line{});
        for (std::size_t i = 0; i < final_lines.size(); ++i)
            out[i].text = final_lines[i];

        // every commit reachable from HEAD, children strictly before
        // parents (post-order DFS, reversed). In that order a commit's
        // pending set is complete the moment its turn comes: every child
        // contributes exactly once, and children always run first - no
        // reliance on timestamps sorting topologically.
        std::map<std::string, Commit> commits;
        std::vector<std::string> order;
        {
            std::set<std::string> visited;
            std::vector<std::pair<std::string, bool>> stack{{head.id, false}};
            while (!stack.empty())
            {
                const std::string id = stack.back().first;
                const bool expanded = stack.back().second;
                stack.pop_back();
                if (expanded)
                {
                    order.push_back(id);
                    continue;
                }
                if (!visited.insert(id).second)
                    continue;
                commits[id] = load_commit(id);
                stack.push_back({id, true});
                const Commit &c = commits[id];
                if (!c.second_parent_id.empty())
                    stack.push_back({c.second_parent_id, false});
                if (!c.parent_id.empty())
                    stack.push_back({c.parent_id, false});
            }
            std::reverse(order.begin(), order.end());
        }

        // HEAD starts holding the whole file; every line travels down to
        // the commit that introduced it
        std::map<std::string, Pending> pending;
        {
            Pending all;
            for (std::size_t i = 0; i < final_lines.size(); ++i)
                all.push_back({i, i});
            pending[head.id] = std::move(all);
        }

        // blobs repeat heavily down a history; read each object once
        std::map<std::string, std::string> blob_cache;
        auto blob_of = [&](const Commit &c) -> std::string
        {
            auto it = c.files.find(path);
            if (it == c.files.end())
                return ""; // the file did not exist here yet
            auto cached = blob_cache.find(it->second);
            if (cached != blob_cache.end())
                return cached->second;
            const std::string text = blob_text(it->second);
            blob_cache[it->second] = text;
            return text;
        };

        for (const std::string &id : order)
        {
            auto hold = pending.find(id);
            if (hold == pending.end() || hold->second.empty())
                continue;
            const Pending pend = std::move(hold->second);
            pending.erase(hold);

            const Commit &c = commits[id];
            const std::string child_text = blob_of(c);
            const std::vector<std::string> child_lines = split_lines(child_text);

            auto retire = [&](const Pending &done)
            {
                for (const auto &item : done)
                {
                    out[item.second].commit_id = c.id;
                    out[item.second].timestamp = c.timestamp;
                }
            };

            // first parent, then second: a line both carry travels through
            // the first, matching the main-line reading of history
            Pending candidates = std::move(pend);
            Pending survivors, owned;
            for (const std::string *parent_id :
                 {&c.parent_id, &c.second_parent_id})
            {
                if (parent_id->empty() || candidates.empty())
                    continue;
                // a parent record that cannot load reads as an empty blob:
                // every pending line then retires here instead of crashing
                const Commit &p = commits[*parent_id];
                const std::string parent_text = p.id.empty() ? "" : blob_of(p);
                survivors.clear();
                owned.clear();
                route(parent_text, child_text, child_lines,
                      candidates, survivors, owned);
                if (!survivors.empty())
                {
                    Pending &slot = pending[*parent_id];
                    slot.insert(slot.end(), survivors.begin(), survivors.end());
                }
                candidates = std::move(owned);
            }
            retire(candidates);
        }

        return out;
    }
}

// -----------------------------------------------------------------------
// the command layer: guards, revision resolution, presentation
// -----------------------------------------------------------------------
bool MyGit::blame(const string &filename, const string &at)
{
    if (!repo_exists())
    {
        cerr << "fatal: not a MyGit repository (run 'mygit init' first)" << endl;
        return false;
    }

    // an explicit revision blames history as it stood there; no argument
    // covers the everyday HEAD case
    string kind;
    string resolved;
    if (at.empty())
    {
        resolved = get_head_commit_hash();
        if (resolved.empty())
        {
            cerr << "error: no commits yet; nothing to blame." << endl;
            return false;
        }
    }
    else
    {
        resolved = resolve_target(at, kind);
        if (resolved.empty())
        {
            if (kind == "branch")
                cerr << "error: branch '" << at << "' has no commits yet." << endl;
            else
                cerr << "error: '" << at << "' is not a branch, a tag, a "
                     << "remote-tracking ref or a commit here." << endl;
            return false;
        }
    }

    Commit head = load_commit_object(resolved);
    auto tracked = head.files.find(filename);
    if (tracked == head.files.end())
    {
        cerr << "error: '" << filename << "' is not tracked by "
             << (at.empty() ? "HEAD" : "'" + at + "'")
             << "; nothing to blame." << endl;
        return false;
    }

    // blame reports committed content, like 'git blame HEAD -- <file>';
    // a tree that drifted gets pointed at 'diff' - on stderr, so pipes
    // and captured output stay clean
    if (file_exists(filename) && hash_content(read_file(filename)) != tracked->second)
        cerr << "note: '" << filename << "' differs on disk; blame shows "
             << (at.empty() ? "HEAD's" : "'" + at + "'s")
             << " committed content" << endl;

    const vector<blaming::Line> lines = blaming::blame(
        head, filename,
        [this](const string &object) { return read_file(objects_dir + "/" + object); },
        [this](const string &commit_id) { return load_commit_object(commit_id); });

    // git-style columns: short hash (painted like log's), the commit's
    // minute-resolution date, a right-aligned line number, the line
    const string numbers = to_string(lines.size());
    for (size_t i = 0; i < lines.size(); ++i)
    {
        cout << term::yellow() << lines[i].commit_id.substr(0, 7) << term::reset()
             << " (" << lines[i].timestamp.substr(0, 16) << ") "
             << setw(static_cast<int>(numbers.size())) << (i + 1) << ") "
             << lines[i].text << endl;
    }
    return true;
}
