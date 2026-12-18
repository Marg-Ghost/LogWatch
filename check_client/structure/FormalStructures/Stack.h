//
// Created by Admin on 09.11.2026.
//

#ifndef AWS_HACKATHAN_STACK_H
#define AWS_HACKATHAN_STACK_H

#include "Item.h"
#include <vector>

class Stack {
private:
    std::vector<Item> items;
    std::size_t max_size;
public:
    explicit Stack(int size);
    //getter && setter
    Item get_top();
    void set_max_size(int max_size);
    //baisc
    void push(Item item);
    Item pop();
    //custome
    bool full();
    void clean();
    bool empty();
    std::size_t size() const;
};



#endif //AWS_HACKATHAN_STACK_H
