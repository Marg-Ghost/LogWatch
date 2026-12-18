//
// Created by Admin on 12.11.2026.
//

#include "PrefixTree.h"

PrefixTree::PrefixTree() = default;

void PrefixTree::insert(const std::string& word) {
    TrieNode* current = &root;
    for (char character : word) {
        const std::string key(1, character);
        TrieNode* child = current->get_child(key);
        if (child == nullptr) {
            child = new TrieNode();
            current->set_new_entry(key, child);
        }
        current = child;
    }
    current->set_end_of_word(true);
}

bool PrefixTree::search(const std::string& word) const {
    const TrieNode* current = &root;
    for (char character : word) {
        current = current->get_child(std::string(1, character));
        if (current == nullptr) {
            return false;
        }
    }
    return current->get_end_of_word();
}

bool PrefixTree::starts_with(const std::string& word) const {
    const TrieNode* current = &root;
    for (char character : word) {
        current = current->get_child(std::string(1, character));
        if (current == nullptr) {
            return false;
        }
    }
    return true;
}

// 1.Findet ein vollständiges gespeichertes Wort am Anfang
// 2.umgedreht genutzt ergibt das eine Suffixsuche.
bool PrefixTree::has_word_prefix(const std::string& word) const {
    const TrieNode* current = &root;
    for (char character : word) {
        current = current->get_child(std::string(1, character));
        if (current == nullptr) {
            return false;
        }
        if (current->get_end_of_word()) {
            return true;
        }
    }
    return false;
}
