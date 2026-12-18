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

std::string reversed(std::string value) {
    std::reverse(value.begin(), value.end());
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
            const std::string keyword = lowercase(line);
            error_tree.insert(keyword);
            // Rückwärts gespeichert werden Schlüsselwort-Endungen zu Trie-Präfixen.
            reversed_error_tree.insert(reversed(keyword));
        }
    }
}

int ErrorDetector::detect_string(const std::string& test) {
    std::string token;
    const auto count_token = [this, &token] {
        if (!token.empty()) {
            // Erst das ganze Wort prüfen, danach bei Bedarf auf eine bekannte Endung.
            if (error_tree.search(token)) {
                ++matched_keywords;
            } else if (reversed_error_tree.has_word_prefix(reversed(token))) {
                ++matched_keywords;
            }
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

std::unordered_map<int, std::string> ErrorDetector::select_error_context(
    const std::vector<std::string>& newest_first) {
    std::size_t mean_error_index = newest_first.size();
    // Die Logs sind neueste zuerst; der erste Treffer markiert die jüngste Fehlerzeile.
    for (std::size_t index = 0; index < newest_first.size(); ++index) {
        const std::size_t previous_matches = matched_keywords;
        detect_string(newest_first[index]);
        if (matched_keywords > previous_matches && mean_error_index == newest_first.size()) {
            mean_error_index = index;
        }
    }

    if (mean_error_index == newest_first.size()) {
        return {};
    }

    // Der Gesamtscore bestimmt, wie viel Kontext um den Fehler mitgesendet wird.
    std::size_t context_radius = 0;
    if (matched_keywords >= 8) {
        context_radius = 5;
    } else if (matched_keywords == 7) {
        context_radius = 3;
    } else if (matched_keywords == 6) {
        context_radius = 2;
    }

    const std::size_t first_index = mean_error_index > context_radius
        ? mean_error_index - context_radius
        : 0;
    const std::size_t last_index = mean_error_index +
        std::min(context_radius, newest_first.size() - mean_error_index - 1);

    std::unordered_map<int, std::string> messages;
    for (std::size_t index = first_index; index <= last_index; ++index) {
        messages.emplace(static_cast<int>(index - first_index + 1), newest_first[index]);
    }
    return messages;
}

//getter && setter
float ErrorDetector::get_probability() const {
    return probability;
}
