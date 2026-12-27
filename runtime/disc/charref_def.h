#pragma once
// Character Reference texts of single characters, given by any mod: mods/<id>/CharRef/characters.txt
//   [character KEY or BT3 id] / [original BT3 id]
//   voice_en, voice_es, profile_en, profile_es, comment_en, comment_es = text   (\n = line break; a blank line in a comment = next message)
// Read by the game (core/hooks/char_ref.inc) and by the mod creator (ui/charref_editor.h)
#include <string>
#include <vector>
#include <array>
#include <map>
#include <fstream>
#include <filesystem>
#include <algorithm>

namespace charref {
enum { VOICE, PROFILE, COMMENT, KINDS };
static const char* const KIND[KINDS] = {"voice", "profile", "comment"};
static const char* const LANG[2] = {"en", "es"};
struct Text {
    std::string t[KINDS][2];
    bool any() const { for (auto& k : t) for (auto& s : k) if (!s.empty()) return true; return false; }
};
struct Entry { bool orig = false; std::string id; Text x; };

inline std::string unescape(const std::string& s) {
    std::string o;
    for (size_t i = 0; i < s.size(); i++) if (s[i] == '\\' && i + 1 < s.size() && s[i + 1] == 'n') { o += '\n'; i++; } else o += s[i];
    return o;
}
inline std::string escape(const std::string& s) { std::string o; for (char c : s) { if (c == '\n') o += "\\n"; else if (c != '\r') o += c; } return o; }
inline std::string trim(const std::string& s) { size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n"); return a == std::string::npos ? "" : s.substr(a, b - a + 1); }
// messages of a comment: blocks separated by blank lines, each on one line
inline std::vector<std::string> messages(const std::string& s) {
    std::vector<std::string> v(1);
    for (size_t a = 0; a <= s.size();) {
        size_t b = s.find('\n', a);
        if (b == std::string::npos) b = s.size();
        std::string l = trim(s.substr(a, b - a));
        if (l.empty()) { if (!v.back().empty()) v.push_back(""); }
        else v.back() += (v.back().empty() ? "" : " ") + l;
        a = b + 1;
    }
    if (v.back().empty()) v.pop_back();
    return v;
}
// what Chi-Chi says, one balloon each: a message too long for its 3 lines goes on in the next one
inline std::vector<std::string> pages(const std::string& s, int most = 120) {
    std::vector<std::string> v;
    auto len = [](const std::string& x) { int n = 0; for (unsigned char c : x) n += (c & 0xC0) != 0x80; return n; };
    for (auto& m : messages(s)) {
        std::string cur;
        for (size_t a = 0; a < m.size();) {
            size_t b = m.find(' ', a);
            if (b == std::string::npos) b = m.size();
            std::string w = m.substr(a, b - a);
            a = b + 1;
            if (w.empty()) continue;
            if (!cur.empty() && len(cur) + 1 + len(w) > most) { v.push_back(cur); cur.clear(); }
            cur += (cur.empty() ? "" : " ") + w;
        }
        if (!cur.empty()) v.push_back(cur);
    }
    return v;
}
inline std::vector<Entry> read(const std::string& path) {
    std::vector<Entry> v;
    std::ifstream f(std::filesystem::u8path(path), std::ios::binary);
    std::string l;
    bool first = true;
    while (f && std::getline(f, l)) {
        if (first && l.size() >= 3 && !l.compare(0, 3, "\xEF\xBB\xBF")) l.erase(0, 3);
        first = false;
        l = trim(l);
        if (l.empty() || l[0] == '#') continue;
        if (l[0] == '[') {
            Entry e;
            size_t s = l.find(' '), z = l.find(']');
            if (s == std::string::npos || z == std::string::npos || z < s) continue;
            e.orig = l.compare(1, s - 1, "original") == 0; e.id = trim(l.substr(s + 1, z - s - 1));
            v.push_back(e);
            continue;
        }
        size_t q = l.find('=');
        if (v.empty() || q == std::string::npos) continue;
        std::string k = trim(l.substr(0, q));
        for (int i = 0; i < KINDS; i++) for (int g = 0; g < 2; g++) if (k == std::string(KIND[i]) + "_" + LANG[g]) v.back().x.t[i][g] = trim(unescape(trim(l.substr(q + 1))));
    }
    return v;
}
inline std::string write(const std::vector<Entry>& v) {
    std::string t = "# Character Reference texts made with the mod creator\n";
    for (auto& e : v) {
        if (!e.x.any()) continue;
        t += std::string("\n[") + (e.orig ? "original " : "character ") + e.id + "]\n";
        for (int i = 0; i < KINDS; i++) for (int g = 0; g < 2; g++) if (!e.x.t[i][g].empty()) t += std::string(KIND[i]) + "_" + LANG[g] + " = " + escape(e.x.t[i][g]) + "\n";
    }
    return t;
}
// the texts of the Character Reference mod (CharRef/<lang>.txt) by list id
inline std::map<int, std::array<std::string, KINDS>> base(const std::string& path) {
    std::map<int, std::array<std::string, KINDS>> o;
    std::map<int, std::string> com;
    std::map<int, int> at, num;
    std::ifstream f(std::filesystem::u8path(path), std::ios::binary);
    std::string l;
    while (f && std::getline(f, l)) {
        while (!l.empty() && l.back() == '\r') l.pop_back();
        if (!l.compare(0, 3, "\xEF\xBB\xBF")) l.erase(0, 3);
        size_t d = l.find('.'), q = l.find('=');
        if (d == std::string::npos || q == std::string::npos || d > q) continue;
        std::string k = l.substr(0, d);
        int i = atoi(l.c_str() + d + 1);
        if (k == "voice") o[i][VOICE] = trim(l.substr(q + 1));
        else if (k == "profile") {   // the hard line breaks of BT3's box go, the paragraphs stay
            std::string p;
            for (auto& m : messages(unescape(l.substr(q + 1)))) p += (p.empty() ? "" : "\n\n") + m;
            o[i][PROFILE] = p;
        }
        else if (k == "comment") com[i] = l.substr(q + 1);
        else if (k == "first") at[i] = atoi(l.c_str() + q + 1);
        else if (k == "count") num[i] = atoi(l.c_str() + q + 1);
    }
    for (auto& e : o) {
        std::string c;
        for (int k = 0; k < std::max(1, num.count(e.first) ? num[e.first] : 1); k++) {
            auto it = com.find(9 + at[e.first] + k);
            if (it == com.end()) break;
            auto m = messages(unescape(it->second));
            std::string one;
            for (auto& x : m) one += (one.empty() ? "" : " ") + x;
            c += (c.empty() ? "" : "\n\n") + one;
        }
        e.second[COMMENT] = c;
    }
    return o;
}
}
