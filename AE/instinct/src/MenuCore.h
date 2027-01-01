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

// Getting the menu up, and keeping the controller on it. The game can take the controls away again (PrismaUI does when a
// page has not been drawn for a while, among other things), which leaves a menu on screen that nothing answers to.
struct Flow {
    enum class State { Closed, Waiting, Settling, Open };
    enum class Do { Nothing, Show, Focus, Close };

    static constexpr double kGiveUp = 15.0;  // waiting for the page or for the pause menu to go
    static constexpr double kSettle = 0.3;   // on screen before it takes the controls, so that it has been drawn
    static constexpr double kLost = 0.5;     // without the controls before asking again
    static constexpr int kTries = 2;         // times they are asked for again

    State state = State::Closed;
    double since = 0, lostAt = -1;
    int tries = 0;

    void Open(double now) {
        state = State::Waiting;
        since = now;
        lostAt = -1;
        tries = 0;
    }
    void Close() { state = State::Closed; }
    bool Up() const { return state == State::Settling || state == State::Open; }

    // ready: the page has loaded. pause: the pause menu is open. focused: the page has the controls.
    Do Step(double now, bool ready, bool pause, bool focused) {
        switch (state) {
        case State::Closed: return Do::Nothing;
        case State::Waiting:
            if (ready && !pause) {
                state = State::Settling;
                since = now;
                return Do::Show;
            }
            return now - since > kGiveUp ? Do::Close : Do::Nothing;
        case State::Settling:
            if (pause) return Do::Close;
            if (now - since < kSettle) return Do::Nothing;
            state = State::Open;
            return Do::Focus;
        case State::Open:
            if (pause) return Do::Close;
            if (focused) {
                lostAt = -1;
                return Do::Nothing;
            }
            if (lostAt < 0) lostAt = now;
            if (now - lostAt < kLost) return Do::Nothing;
            if (tries >= kTries) return Do::Close;
            ++tries;
            lostAt = -1;
            return Do::Focus;
        }
        return Do::Nothing;
    }
};

}
