// FPVCam: a small JSON reader, for the engine's status objects and the config file. Read-only values; numbers
// are doubles; a lookup that misses gives a null value, so chains like j["watch"]["fps"].num() need no checks.
// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <cstdlib>
#include <map>
#include <string>
#include <vector>

namespace fpvcam {

class Json {
 public:
  enum class Type { Null, Bool, Number, String, Array, Object };

  Json() = default;
  static Json parse(const std::string &text) {
    Parser p{text.c_str(), text.c_str() + text.size()};
    Json v = p.value();
    p.space();
    return p.ok && p.at == p.end ? v : Json();
  }

  Type type() const { return type_; }
  bool is_null() const { return type_ == Type::Null; }
  bool is_object() const { return type_ == Type::Object; }
  bool boolean(bool fallback = false) const {
    return type_ == Type::Bool ? bool_ : type_ == Type::Number ? num_ != 0 : fallback;
  }
  double num(double fallback = 0) const { return type_ == Type::Number ? num_ : type_ == Type::Bool ? bool_ : fallback; }
  int integer(int fallback = 0) const { return type_ == Type::Number ? static_cast<int>(num_) : fallback; }
  const std::string &str() const { return str_; }
  std::string str(const char *fallback) const { return type_ == Type::String ? str_ : std::string(fallback); }
  const std::vector<Json> &items() const { return items_; }
  size_t size() const { return items_.size(); }
  bool has(const std::string &key) const { return members_.count(key) != 0; }
  const Json &operator[](const std::string &key) const {
    const auto it = members_.find(key);
    return it == members_.end() ? null() : it->second;
  }
  const Json &operator[](size_t i) const { return i < items_.size() ? items_[i] : null(); }

  // text as a JSON string literal, quotes included
  static std::string quote(const std::string &text) {
    std::string out = "\"";
    for (const char c : text) {
      if (c == '"' || c == '\\') {
        out += '\\';
        out += c;
      } else if (static_cast<unsigned char>(c) < 0x20) {
        char esc[8];
        snprintf(esc, sizeof esc, "\\u%04x", c);
        out += esc;
      } else {
        out += c;
      }
    }
    return out + "\"";
  }

 private:
  static const Json &null() {
    static const Json none;
    return none;
  }

  struct Parser {
    const char *at, *end;
    bool ok = true;
    int depth = 0;

    void space() {
      while (at < end && (*at == ' ' || *at == '\t' || *at == '\n' || *at == '\r')) at++;
    }
    bool take(char c) {
      space();
      if (at < end && *at == c) {
        at++;
        return true;
      }
      return false;
    }
    bool word(const char *w) {
      const size_t n = strlen(w);
      if (static_cast<size_t>(end - at) >= n && strncmp(at, w, n) == 0) {
        at += n;
        return true;
      }
      return false;
    }
    Json fail() {
      ok = false;
      return Json();
    }
    std::string string() {
      std::string out;
      while (at < end && *at != '"') {
        if (*at == '\\' && at + 1 < end) {
          at++;
          switch (*at) {
            case 'n': out += '\n'; break;
            case 't': out += '\t'; break;
            case 'r': out += '\r'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'u': {
              if (end - at < 5) {
                ok = false;
                return out;
              }
              const unsigned cp = static_cast<unsigned>(strtoul(std::string(at + 1, at + 5).c_str(), nullptr, 16));
              at += 4;
              if (cp < 0x80) {
                out += static_cast<char>(cp);
              } else if (cp < 0x800) {
                out += static_cast<char>(0xC0 | (cp >> 6));
                out += static_cast<char>(0x80 | (cp & 0x3F));
              } else {
                out += static_cast<char>(0xE0 | (cp >> 12));
                out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
                out += static_cast<char>(0x80 | (cp & 0x3F));
              }
              break;
            }
            default: out += *at;
          }
          at++;
        } else {
          out += *at++;
        }
      }
      if (at >= end) ok = false;
      else at++;  // the closing quote
      return out;
    }
    Json value() {
      if (++depth > 64) return fail();
      space();
      Json v;
      if (at >= end) return fail();
      if (*at == '{') {
        at++;
        v.type_ = Type::Object;
        if (!take('}')) {
          do {
            if (!take('"')) return fail();
            std::string key = string();
            if (!ok || !take(':')) return fail();
            v.members_[std::move(key)] = value();
            if (!ok) return Json();
          } while (take(','));
          if (!take('}')) return fail();
        }
      } else if (*at == '[') {
        at++;
        v.type_ = Type::Array;
        if (!take(']')) {
          do {
            v.items_.push_back(value());
            if (!ok) return Json();
          } while (take(','));
          if (!take(']')) return fail();
        }
      } else if (*at == '"') {
        at++;
        v.type_ = Type::String;
        v.str_ = string();
      } else if (word("true")) {
        v.type_ = Type::Bool;
        v.bool_ = true;
      } else if (word("false")) {
        v.type_ = Type::Bool;
      } else if (word("null")) {
      } else {
        char *stop = nullptr;
        const std::string rest(at, static_cast<size_t>(end - at) < 40 ? end : at + 40);
        const double d = strtod(rest.c_str(), &stop);
        if (stop == rest.c_str()) return fail();
        at += stop - rest.c_str();
        v.type_ = Type::Number;
        v.num_ = d;
      }
      depth--;
      return v;
    }
  };

  Type type_ = Type::Null;
  bool bool_ = false;
  double num_ = 0;
  std::string str_;
  std::vector<Json> items_;
  std::map<std::string, Json> members_;
};

}  // namespace fpvcam
