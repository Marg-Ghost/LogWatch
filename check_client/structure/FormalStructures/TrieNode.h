//
// Created by Admin on 12.11.2026.
//

#ifndef AWS_HACKATHAN_TRIENODE_H
#define AWS_HACKATHAN_TRIENODE_H

#include <string>
#include <unordered_map>

class TrieNode {
private:
    std::unordered_map<std::string, TrieNode*> children;
    bool end_of_word;
public:
    TrieNode();
    ~TrieNode();
    TrieNode(const TrieNode&) = delete;
    TrieNode& operator=(const TrieNode&) = delete;
    //getter & setter
    std::unordered_map<std::string, TrieNode*> get_children() const;
    TrieNode* get_child(const std::string& key) const;
    void set_new_entry(std::string, TrieNode*);
    void set_end_of_word(bool);
    bool get_end_of_word() const;
};



#endif //AWS_HACKATHAN_TRIENODE_H
