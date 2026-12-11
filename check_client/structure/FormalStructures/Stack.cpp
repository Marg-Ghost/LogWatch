//
// Created by Admin on 09.11.2026.
//

#include "Stack.h"

#include <cstddef>
#include <stdexcept>
#include <utility>

Stack::Stack(int size) : max_size(0) {
    set_max_size(size);
}

Item Stack::get_top() {
    if (items.empty()) {
        throw std::out_of_range("Cannot get the top of an empty stack");
    }
    return items.back();
}

void Stack::set_max_size(int max_size) {
    if (max_size < 0) {
        throw std::invalid_argument("Stack capacity cannot be negative");
    }
    this->max_size = static_cast<std::size_t>(max_size);
    clean();
}

Item Stack::pop() {
    if (items.empty()) {
        throw std::out_of_range("Cannot pop an empty stack");
    }
    Item item = items.back();
    items.pop_back();
    return item;
}

void Stack::push(Item item) {
    if (max_size == 0) {
        return;
    }
    items.push_back(std::move(item));
    clean();
}

bool Stack::full() {
    return items.size() >= max_size;
}

void Stack::clean() {
    if (items.size() > max_size) {
        items.erase(items.begin(), items.begin() + static_cast<std::ptrdiff_t>(items.size() - max_size));
    }
}

bool Stack::empty() {
    return items.empty();
}

std::size_t Stack::size() const {
    return items.size();
}