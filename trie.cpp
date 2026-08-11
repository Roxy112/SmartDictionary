#include "trie.h"

#include <algorithm>
#include <array>
#include <memory>
#include <numeric>
#include <utility>

struct Trie::Node {
    std::optional<EntryReference> reference;
    std::array<std::unique_ptr<Node>, 26> children{};
};

Trie::Trie()
    : root_(std::make_unique<Node>()) {
}

Trie::~Trie() = default;
Trie::Trie(Trie &&) noexcept = default;
Trie &Trie::operator=(Trie &&) noexcept = default;

bool Trie::insert(const std::string &word, const EntryReference &reference) {
    const auto normalizedWord = normalizeWord(word);
    if (!normalizedWord.has_value() || reference.entryId <= 0) {
        return false;
    }

    Node *current = root_.get();
    for (const char character : *normalizedWord) {
        const std::size_t index = childIndex(character);
        if (!current->children[index]) {
            current->children[index] = std::make_unique<Node>();
        }
        current = current->children[index].get();
    }

    current->reference = reference;
    return true;
}

std::optional<EntryReference> Trie::find(const std::string &word) const {
    const auto normalizedWord = normalizeWord(word);
    if (!normalizedWord.has_value()) {
        return std::nullopt;
    }

    const Node *node = findNode(*normalizedWord);
    return node == nullptr ? std::nullopt : node->reference;
}

std::vector<TrieMatch> Trie::autocomplete(const std::string &prefix,
                                          std::size_t maxResults) const {
    const auto normalizedPrefix = normalizeWord(prefix);
    if (!normalizedPrefix.has_value()) {
        return {};
    }

    const Node *node = findNode(*normalizedPrefix);
    if (node == nullptr) {
        return {};
    }

    std::vector<TrieMatch> results;
    std::string currentWord = *normalizedPrefix;
    collectWords(*node, currentWord, results, maxResults);
    return results;
}

std::vector<TrieMatch> Trie::searchSimilar(const std::string &word, int maxCost,
                                           std::size_t maxResults) const {
    const auto normalizedWord = normalizeWord(word);
    if (!normalizedWord.has_value() || maxCost < 0 || !root_) {
        return {};
    }

    std::vector<int> initialRow(normalizedWord->size() + 1);
    std::iota(initialRow.begin(), initialRow.end(), 0);

    std::vector<TrieMatch> results;
    std::string currentWord;
    currentWord.reserve(normalizedWord->size() + static_cast<std::size_t>(maxCost));

    for (std::size_t index = 0; index < root_->children.size(); ++index) {
        const auto &child = root_->children[index];
        if (!child) {
            continue;
        }

        currentWord.push_back(static_cast<char>('a' + index));
        collectSimilarWords(*child, currentWord, *normalizedWord, initialRow,
                            maxCost, maxResults, results);
        currentWord.pop_back();

        if (maxResults != 0 && results.size() >= maxResults) {
            break;
        }
    }

    return results;
}

bool Trie::remove(const std::string &word) {
    const auto normalizedWord = normalizeWord(word);
    if (!normalizedWord.has_value() || !root_) {
        return false;
    }

    bool removed = false;
    removeWord(*root_, *normalizedWord, 0, removed);
    return removed;
}

std::optional<std::string> Trie::normalizeWord(const std::string &word) {
    if (word.empty()) {
        return std::nullopt;
    }

    std::string normalized;
    normalized.reserve(word.size());
    for (const unsigned char character : word) {
        if (character >= 'A' && character <= 'Z') {
            normalized.push_back(static_cast<char>(character - 'A' + 'a'));
        } else if (character >= 'a' && character <= 'z') {
            normalized.push_back(static_cast<char>(character));
        } else {
            return std::nullopt;
        }
    }

    return normalized;
}

std::size_t Trie::childIndex(char character) {
    return static_cast<std::size_t>(character - 'a');
}

bool Trie::hasChildren(const Node &node) {
    return std::any_of(node.children.begin(), node.children.end(),
                       [](const auto &child) { return child != nullptr; });
}

void Trie::collectWords(const Node &node, std::string &currentWord,
                        std::vector<TrieMatch> &results, std::size_t maxResults) {
    if (maxResults != 0 && results.size() >= maxResults) {
        return;
    }

    if (node.reference.has_value()) {
        results.push_back({currentWord, *node.reference});
    }

    for (std::size_t index = 0; index < node.children.size(); ++index) {
        const auto &child = node.children[index];
        if (!child) {
            continue;
        }

        currentWord.push_back(static_cast<char>('a' + index));
        collectWords(*child, currentWord, results, maxResults);
        currentWord.pop_back();

        if (maxResults != 0 && results.size() >= maxResults) {
            return;
        }
    }
}

void Trie::collectSimilarWords(const Node &node, const std::string &currentWord,
                               const std::string &targetWord,
                               const std::vector<int> &previousRow, int maxCost,
                               std::size_t maxResults,
                               std::vector<TrieMatch> &results) {
    if (maxResults != 0 && results.size() >= maxResults) {
        return;
    }

    std::vector<int> currentRow(targetWord.size() + 1);
    currentRow[0] = previousRow[0] + 1;
    int minimumCost = currentRow[0];

    for (std::size_t index = 1; index < currentRow.size(); ++index) {
        const int insertion = currentRow[index - 1] + 1;
        const int deletion = previousRow[index] + 1;
        const int replacement = previousRow[index - 1]
            + (currentWord.back() == targetWord[index - 1] ? 0 : 1);
        currentRow[index] = std::min({insertion, deletion, replacement});
        minimumCost = std::min(minimumCost, currentRow[index]);
    }

    if (node.reference.has_value() && currentRow.back() <= maxCost) {
        results.push_back({currentWord, *node.reference});
    }

    if (minimumCost > maxCost || (maxResults != 0 && results.size() >= maxResults)) {
        return;
    }

    for (std::size_t index = 0; index < node.children.size(); ++index) {
        const auto &child = node.children[index];
        if (!child) {
            continue;
        }

        collectSimilarWords(*child, currentWord + static_cast<char>('a' + index),
                            targetWord, currentRow, maxCost, maxResults, results);
        if (maxResults != 0 && results.size() >= maxResults) {
            return;
        }
    }
}

bool Trie::removeWord(Node &node, const std::string &word, std::size_t depth,
                      bool &removed) {
    if (depth == word.size()) {
        if (!node.reference.has_value()) {
            return false;
        }

        node.reference.reset();
        removed = true;
        return !hasChildren(node);
    }

    const std::size_t index = childIndex(word[depth]);
    auto &child = node.children[index];
    if (!child) {
        return false;
    }

    if (removeWord(*child, word, depth + 1, removed)) {
        child.reset();
    }

    return !node.reference.has_value() && !hasChildren(node);
}

const Trie::Node *Trie::findNode(const std::string &normalizedWord) const {
    if (!root_) {
        return nullptr;
    }

    const Node *current = root_.get();
    for (const char character : normalizedWord) {
        const auto &child = current->children[childIndex(character)];
        if (!child) {
            return nullptr;
        }
        current = child.get();
    }
    return current;
}
