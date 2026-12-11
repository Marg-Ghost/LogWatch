#ifndef AWS_HACKATHAN_ITEM_H
#define AWS_HACKATHAN_ITEM_H

#include <memory>
#include <string>

class Item {
private:
    std::shared_ptr<Item> next;
    std::string data;
public:
    explicit Item(std::string error);
    //getter && setter
    void set_next(Item below);
    Item get_next();
    void set_data(Item data);
    void set_data(std::string data);
    std::string get_data() const;
};



#endif //AWS_HACKATHAN_ITEM_H
