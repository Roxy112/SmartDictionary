#include "trie.h"

#include <algorithm>
#include <cassert>

namespace {

bool contains(const std::vector<TrieMatch> &matches, const std::string &word) {
    return std::any_of(matches.cbegin(), matches.cend(), [&word](const TrieMatch &match) {
        return match.word == word;
    });
}

} // namespace

int main() {
    Trie dictionary;
    const EntryReference apple{1, EntrySource::Base, 120};
    const EntryReference apply{2, EntrySource::Base, 350};
    const EntryReference application{3, EntrySource::User, 0};

    assert(dictionary.insert("Apple", apple));
    assert(dictionary.insert("apply", apply));
    assert(dictionary.insert("application", application));
    assert(!dictionary.insert("app-le", apple));
    assert(!dictionary.insert(u8"苹果", apple));

    const auto foundApple = dictionary.find("APPLE");
    assert(foundApple.has_value());
    assert(foundApple->entryId == apple.entryId);
    assert(!dictionary.find("apple!").has_value());

    const auto completions = dictionary.autocomplete("app");
    assert(contains(completions, "apple"));
    assert(contains(completions, "apply"));
    assert(dictionary.autocomplete("app!").empty());

    const auto similar = dictionary.searchSimilar("aple", 1);
    assert(contains(similar, "apple"));
    assert(dictionary.searchSimilar("aple", 1, 1).size() == 1);

    assert(dictionary.remove("apple"));
    assert(!dictionary.find("apple").has_value());
    assert(!dictionary.remove("apple"));
    assert(dictionary.find("apply").has_value());
    return 0;
}
