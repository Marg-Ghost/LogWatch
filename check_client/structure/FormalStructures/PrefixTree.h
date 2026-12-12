//
// Created by Admin on 12.11.2026.
//

#ifndef AWS_HACKATHAN_PREFIXTREE_H
#define AWS_HACKATHAN_PREFIXTREE_H

#include "TrieNode.h"

class PrefixTree {
private:
    TrieNode root;
public:
    PrefixTree();
    //actions
    void insert(const std::string& word);
    bool search(const std::string& word) const;
    bool starts_with(const std::string& word) const;
    bool has_word_prefix(const std::string& word) const;
};



#endif //AWS_HACKATHAN_PREFIXTREE_H
