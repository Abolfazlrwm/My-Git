#ifndef MYGIT_VERSION_HPP
#define MYGIT_VERSION_HPP

namespace mygit
{
    // keep in sync with the release tags; v1.17.0 re-lays out the index
    // and the commit records so paths hold spaces, with a self-upgrading
    // migration for repositories from older versions
    constexpr const char *VERSION = "1.17.0";
}

#endif
