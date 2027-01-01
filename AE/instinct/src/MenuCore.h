#pragma once
// Writing changed settings back into an ini without disturbing the rest of it. No game types.
#include <map>
#include <string>
#include <string_view>

namespace Scintilla::Menu {

// The text with these keys of [Main] set: lines already there are rewritten, new ones go at the end of the section.
inline std::string MergeMain(std::string_view text, const std::map<std::string, int>& values) {
    const auto trimmed = [](std::string_view s) {
        const auto first = s.find_first_not_of(" \t\r\n");
        if (first == std::string_view::npos) return std::string_view{};
        return s.substr(first, s.find_last_not_of(" \t\r\n") - first + 1);
    };
    auto left = values;
    std::string out;
    bool inMain = false, sawMain = false;
    const auto rest = [&] {
        for (const auto& [key, value] : left) out += key + "=" + std::to_string(value) + "\r\n";
        left.clear();
    };
    if (text.starts_with("\xef\xbb\xbf")) text.remove_prefix(3);
    while (!text.empty()) {
        const auto end = text.find('\n');
        const auto line = text.substr(0, end == std::string_view::npos ? text.size() : end + 1);
        text.remove_prefix(line.size());
        const auto bare = trimmed(line);
        if (!bare.empty() && bare.front() == '[') {
            if (inMain) rest();
            inMain = bare == "[Main]";
            sawMain = sawMain || inMain;
        } else if (const auto eq = bare.find('='); inMain && eq != std::string_view::npos) {
            const std::string key{trimmed(bare.substr(0, eq))};
            if (const auto it = left.find(key); it != left.end()) {
                out += key + "=" + std::to_string(it->second) + "\r\n";
                left.erase(it);
                continue;
            }
        }
        out += line;
    }
    if (!out.empty() && out.back() != '\n') out += "\r\n";
    if (!left.empty() && !(sawMain && inMain)) out += "[Main]\r\n";
    rest();
    return out;
}

}
