//
// Created by Admin on 12.11.2026.
//

#include "TrieNode.h"

#include <utility>

TrieNode::TrieNode() {
    end_of_word = false;
}

TrieNode::~TrieNode() {
    for (const auto& [key, child] : children) {
        delete child;
    }
}

std::unordered_map<std::string, TrieNode*> TrieNode::get_children() const {
    return children;
}

TrieNode* TrieNode::get_child(const std::string& key) const {
    const auto child = children.find(key);
    return child == children.end() ? nullptr : child->second;
}

void TrieNode::set_new_entry(std::string key, TrieNode* child) {
    const auto [entry, inserted] = children.emplace(std::move(key), child);
    if (!inserted && entry->second != child) {
        delete child;
    }
}

void TrieNode::set_end_of_word(bool value) {
    end_of_word = value;
}

bool TrieNode::get_end_of_word() const {
    return end_of_word;
}