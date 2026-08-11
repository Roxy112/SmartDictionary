#ifndef DICTIONARYTYPES_H
#define DICTIONARYTYPES_H

#include <cstdint>
#include <string>

enum class EntrySource : std::uint8_t {
    Base,
    User
};

struct EntryReference {
    std::int64_t entryId = 0;
    EntrySource source = EntrySource::Base;
    int bncRank = 0;
};

struct TrieMatch {
    std::string word;
    EntryReference reference;
};

#endif // DICTIONARYTYPES_H
