//
// Created by Admin on 09.11.2026.
//

#include "Item.h"

#include <stdexcept>
#include <utility>

Item::Item(std::string data) : data(std::move(data)) {
}

void Item::set_next(Item below) {
    this->next = std::make_shared<Item>(std::move(below));
}

Item Item::get_next() {
    if (!next) {
        throw std::logic_error("Item has no next item");
    }
    return *next;
}

void Item::set_data(Item data) {
    this->data = data.get_data();
}

void Item::set_data(std::string data) {
    this->data = std::move(data);
}

std::string Item::get_data() const {
    return data;
}