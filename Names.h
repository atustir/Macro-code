#pragma once
#include <cctype>
#include <cstdlib>
#include <string>

namespace cm {

inline std::string trimCopy(const std::string& s) {
  const char* ws = " \t\r\n";
  auto a = s.find_first_not_of(ws);
  if (a == std::string::npos) return {};
  auto b = s.find_last_not_of(ws);
  return s.substr(a, b - a + 1);
}

inline int parseKeyName(const std::string& text) {
  std::string u;
  for (char c : trimCopy(text)) u.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
  if (u.empty()) return 0;
  if (u.size() == 1) {
    char c = u[0];
    if (c >= 'A' && c <= 'Z') return 29 + (c - 'A');
    if (c >= '0' && c <= '9') return 7 + (c - '0');
  }
  struct Named { const char* n; int c; };
  static const Named kNamed[] = {
      {"SPACE", 62}, {"ENTER", 66}, {"TAB", 61}, {"ESC", 111}, {"ESCAPE", 111}, {"SHIFT", 59}, {"LSHIFT", 59},
      {"RSHIFT", 60}, {"CTRL", 113}, {"CONTROL", 113}, {"LCTRL", 113}, {"RCTRL", 114}, {"ALT", 57}, {"LALT", 57},
      {"RALT", 58}, {"BACKSPACE", 67}, {"DEL", 67}, {"UP", 19}, {"DOWN", 20}, {"LEFT", 21}, {"RIGHT", 22},
      {"SLASH", 76}, {"COMMA", 55}, {"PERIOD", 56}, {"MINUS", 69}, {"EQUALS", 70}};
  for (const auto& n : kNamed) if (u == n.n) return n.c;
  if (u.size() >= 2 && u[0] == 'F') {
    int n = 0;
    for (size_t i = 1; i < u.size(); ++i) {
      if (!std::isdigit(static_cast<unsigned char>(u[i]))) { n = -1; break; }
      n = n * 10 + (u[i] - '0');
    }
    if (n >= 1 && n <= 12) return 131 + (n - 1);
  }
  return 0;
}

inline bool charToKey(unsigned char c, int& code, int& meta) {
  constexpr int kShift = 0x41;
  meta = 0;
  if (c >= 'a' && c <= 'z') { code = 29 + (c - 'a'); return true; }
  if (c >= 'A' && c <= 'Z') { code = 29 + (c - 'A'); meta = kShift; return true; }
  if (c >= '0' && c <= '9') { code = 7 + (c - '0'); return true; }
  struct Sym { char ch; int code; int meta; };
  static const Sym kSyms[] = {
      {' ', 62, 0}, {'!', 8, kShift}, {'@', 9, kShift}, {'#', 10, kShift}, {'$', 11, kShift}, {'%', 12, kShift},
      {'^', 13, kShift}, {'&', 14, kShift}, {'*', 15, kShift}, {'(', 16, kShift}, {')', 7, kShift},
      {'`', 68, 0}, {'~', 68, kShift}, {'-', 69, 0}, {'_', 69, kShift}, {'=', 70, 0}, {'+', 70, kShift},
      {'[', 71, 0}, {'{', 71, kShift}, {']', 72, 0}, {'}', 72, kShift}, {'\\', 73, 0}, {'|', 73, kShift},
      {';', 74, 0}, {':', 74, kShift}, {'\'', 75, 0}, {'"', 75, kShift}, {',', 55, 0}, {'<', 55, kShift},
      {'.', 56, 0}, {'>', 56, kShift}, {'/', 76, 0}, {'?', 76, kShift}, {'\n', 66, 0}};
  for (const auto& s : kSyms) {
    if (static_cast<unsigned char>(s.ch) == c) { code = s.code; meta = s.meta; return true; }
  }
  return false;
}

inline std::string encodeScriptName(const std::string& name) {
  static const char* hex = "0123456789ABCDEF";
  std::string out;
  for (size_t i = 0; i < name.size(); ++i) {
    const unsigned char c = static_cast<unsigned char>(name[i]);
    const bool plain = std::isalnum(c) || c == '_' || c == '-' || c == ' ' || (c == '.' && i > 0);
    if (plain && c < 128) out.push_back(static_cast<char>(c));
    else { out.push_back('%'); out.push_back(hex[c >> 4]); out.push_back(hex[c & 15]); }
  }
  return out;
}

}  // namespace cm
