//
// Created by Admin on 09.11.2026.
//

#ifndef AWS_HACKATHAN_ERRORDETECTOR_H
#define AWS_HACKATHAN_ERRORDETECTOR_H

/*
 *Der Detektor soll für ein Docker objekt eine Wahrscheinlichkiet ermitteln von einem Fehler befallen zu sein
 *Sodass untershciedlcih gehandelt werden kann.
 *Es werden je nach Wahrschienlichkeit eines Befalls die Menge an Kontext bestimmt der mitgesendet werden muss
 *Somit wird absteigend unterschiedlich große Pakete an die AWS KI gesendet:
 * below 30% -> nothing
 * below 50% -> send the stack with 3 str from the Log
 * below 80% -> send the stack with 5 str from the Log
 * till 100% -> send the stack with 10 str from the Log
 *
 * To minimize API calls but get the problems discoverd and solved
 */

#include "../FormalStructures/PrefixTree.h"

#include <string>
#include <unordered_map>
#include <vector>

class ErrorDetector {
private:
    float probability;
    std::size_t matched_keywords;
    PrefixTree error_tree;
    PrefixTree reversed_error_tree;
public:
    explicit ErrorDetector(std::string keyword_file = {});

    //logic
    /*
     * Either returns:
     * -> 0 : no Error break probability == 0
     * -> 1 : probability > 0, continue checking the remaining logs
     * -> 2 : maximum probability reached
     */
    int detect_string(const std::string& test);
    std::unordered_map<int, std::string> select_error_context(const std::vector<std::string>& newest_first);

    //getter && setter
    float get_probability() const;

};



#endif //AWS_HACKATHAN_ERRORDETECTOR_H
