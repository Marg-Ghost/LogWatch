//
// Created by Admin on 09.11.2026.
//

#include "ErrorDetector.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <stdexcept>
#include <utility>

namespace {
std::string lowercase(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return value;
}
}

ErrorDetector::ErrorDetector(std::string keyword_file) : probability(0.0F), matched_keywords(0) {
    // warum läd man hier ein backup wenn die logs nicht gefunden werden wa sist denn das für ein schwachsinn!
    // wenn keine logs gefunden werden dann muss deas programm gekilled werden -test
    if (keyword_file.empty()) {
#ifdef LOGWATCH_ERROR_KEYWORDS_PATH
        keyword_file = LOGWATCH_ERROR_KEYWORDS_PATH;
#else
        keyword_file = "../get_logs/error_fails.txt";
#endif
    }

    std::ifstream file(keyword_file);
    if (!file.is_open()) {
        throw std::runtime_error("Error detector could not open keyword file: " + keyword_file);
    }
    std::string line;
    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (!line.empty()) {
            error_tree.insert(lowercase(line));
        }
    }
}

int ErrorDetector::detect_string(const std::string& test) {
    std::string token;
    const auto count_token = [this, &token] {
        if (!token.empty() && error_tree.search(token)) {
            ++matched_keywords;
        }
        token.clear();
    };

    for (unsigned char character : test) {
        if (std::isalnum(character)) {
            token.push_back(static_cast<char>(std::tolower(character)));
        } else {
            count_token();
        }
    }
    count_token();

    if (matched_keywords == 0) {
        probability = 0.0F;
        return 0;
    }
    if (matched_keywords >= 8) {
        probability = 1.0F;
        return 2;
    }

    constexpr double exponent = 0.5;
    const double matches = static_cast<double>(matched_keywords);
    probability = static_cast<float>((std::exp(exponent * matches) - 1.0) /
                                     (std::exp(exponent * 8.0) - 1.0));
    return 1;
}

//getter && setter
float ErrorDetector::get_probability() const {
    return probability;
}
