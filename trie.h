#ifndef TRIE_H
#define TRIE_H

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "dictionarytypes.h"

// Trie 只负责英文单词索引，完整释义由 SQLite 仓储按 entryId 读取。
class Trie {
public:
    Trie();
    ~Trie();

    Trie(const Trie &) = delete;
    Trie &operator=(const Trie &) = delete;
    Trie(Trie &&) noexcept;
    Trie &operator=(Trie &&) noexcept;

    bool insert(const std::string &word, const EntryReference &reference);
    std::optional<EntryReference> find(const std::string &word) const;
    std::vector<TrieMatch> autocomplete(const std::string &prefix,
                                        std::size_t maxResults = 0) const;
    std::vector<TrieMatch> searchSimilar(const std::string &word,
                                         int maxCost = 2,
                                         std::size_t maxResults = 50) const;
    bool remove(const std::string &word);

private:
    struct Node;

    static std::optional<std::string> normalizeWord(const std::string &word);
    static std::size_t childIndex(char character);
    static bool hasChildren(const Node &node);
    static void collectWords(const Node &node, std::string &currentWord,
                             std::vector<TrieMatch> &results, std::size_t maxResults);
    static void collectSimilarWords(const Node &node, const std::string &currentWord,
                                    const std::string &targetWord,
                                    const std::vector<int> &previousRow, int maxCost,
                                    std::size_t maxResults,
                                    std::vector<TrieMatch> &results);
    static bool removeWord(Node &node, const std::string &word, std::size_t depth,
                           bool &removed);

    const Node *findNode(const std::string &normalizedWord) const;

    std::unique_ptr<Node> root_;
};

#endif // TRIE_H
