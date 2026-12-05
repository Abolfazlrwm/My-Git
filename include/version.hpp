#ifndef MYGIT_VERSION_HPP
#define MYGIT_VERSION_HPP

namespace mygit
{
    // keep in sync with the release tags; v1.18.0 turns diff and log
    // into review tools: diff speaks every ref form (two snapshots, a
    // snapshot against the worktree or the index), log starts anywhere
    // and caps with -n
    constexpr const char *VERSION = "1.18.0";
}

#endif
