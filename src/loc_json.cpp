#include "loc_json.h"

#include <cctype>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace loc {

uint32_t JsonNode::AsUint32() const {
  if (type != JsonNodeType::kNumber) return 0;
  if (number_value < 0.0) return 0;
  if (number_value > static_cast<double>(std::numeric_limits<uint32_t>::max()))
    return std::numeric_limits<uint32_t>::max();
  return static_cast<uint32_t>(number_value);
}

uint64_t JsonNode::AsUint64() const {
  if (type != JsonNodeType::kNumber) return 0;
  if (number_value < 0.0) return 0;
  if (number_value > static_cast<double>(std::numeric_limits<uint64_t>::max()))
    return std::numeric_limits<uint64_t>::max();
  return static_cast<uint64_t>(number_value);
}

// -------------------------------------------------------------------
// JsonParser
// -------------------------------------------------------------------

JsonParseStatus JsonParser::Parse(const std::string& input, JsonNode& out) {
  if (input.size() > kMaxInputSize) {
    return JsonParseStatus::kOversized;
  }
  JsonParser parser;
  parser.p_ = input.c_str();
  parser.end_ = input.c_str() + input.size();
  parser.depth_ = 0;
  parser.SkipWhitespace();
  if (parser.AtEnd()) {
    return JsonParseStatus::kMalformed;
  }
  auto status = parser.ParseValue(out);
  if (status != JsonParseStatus::kOk) return status;
  parser.SkipWhitespace();
  if (!parser.AtEnd()) {
    return JsonParseStatus::kMalformed;
  }
  return JsonParseStatus::kOk;
}

void JsonParser::SkipWhitespace() {
  while (p_ < end_ && (*p_ == ' ' || *p_ == '\t' || *p_ == '\n' || *p_ == '\r')) {
    ++p_;
  }
}

bool JsonParser::Consume(char c) {
  SkipWhitespace();
  if (p_ < end_ && *p_ == c) {
    ++p_;
    return true;
  }
  return false;
}

JsonParseStatus JsonParser::ParseValue(JsonNode& out) {
  SkipWhitespace();
  if (AtEnd()) return JsonParseStatus::kUnexpectedEnd;

  if (depth_ > kMaxDepth) return JsonParseStatus::kTooDeep;

  char c = Peek();
  if (c == '"') {
    out.type = JsonNodeType::kString;
    return ParseString(out.string_value);
  }
  if (c == '{') {
    return ParseObject(out);
  }
  if (c == '[') {
    return ParseArray(out);
  }
  if (c == 't' || c == 'f') {
    if (end_ - p_ >= 4 && std::strncmp(p_, "true", 4) == 0) {
      p_ += 4;
      out.type = JsonNodeType::kBool;
      out.bool_value = true;
      return JsonParseStatus::kOk;
    }
    if (end_ - p_ >= 5 && std::strncmp(p_, "false", 5) == 0) {
      p_ += 5;
      out.type = JsonNodeType::kBool;
      out.bool_value = false;
      return JsonParseStatus::kOk;
    }
    return JsonParseStatus::kMalformed;
  }
  if (c == 'n') {
    if (end_ - p_ >= 4 && std::strncmp(p_, "null", 4) == 0) {
      p_ += 4;
      out.type = JsonNodeType::kNull;
      return JsonParseStatus::kOk;
    }
    return JsonParseStatus::kMalformed;
  }
  if (c == '-' || (c >= '0' && c <= '9')) {
    return ParseNumber(out);
  }
  return JsonParseStatus::kMalformed;
}

JsonParseStatus JsonParser::ParseString(std::string& out) {
  if (!Consume('"')) return JsonParseStatus::kMalformed;
  out.clear();
  while (p_ < end_) {
    char c = *p_;
    if (c == '"') {
      ++p_;
      return JsonParseStatus::kOk;
    }
    if (c == '\\') {
      ++p_;
      if (p_ >= end_) return JsonParseStatus::kMalformed;
      char esc = *p_;
      switch (esc) {
        case '"': out += '"'; break;
        case '\\': out += '\\'; break;
        case '/': out += '/'; break;
        case 'b': out += '\b'; break;
        case 'f': out += '\f'; break;
        case 'n': out += '\n'; break;
        case 'r': out += '\r'; break;
        case 't': out += '\t'; break;
        case 'u': {
          if (end_ - p_ < 5) return JsonParseStatus::kMalformed;
          // Parse 4 hex digits
          unsigned int codepoint = 0;
          for (int i = 0; i < 4; ++i) {
            ++p_;
            char h = *p_;
            int digit = 0;
            if (h >= '0' && h <= '9') digit = h - '0';
            else if (h >= 'a' && h <= 'f') digit = h - 'a' + 10;
            else if (h >= 'A' && h <= 'F') digit = h - 'A' + 10;
            else return JsonParseStatus::kMalformed;
            codepoint = (codepoint << 4) | digit;
          }
          // Simple BMP-only encoding to UTF-8
          if (codepoint < 0x80) {
            out += static_cast<char>(codepoint);
          } else if (codepoint < 0x800) {
            out += static_cast<char>(0xC0 | (codepoint >> 6));
            out += static_cast<char>(0x80 | (codepoint & 0x3F));
          } else {
            out += static_cast<char>(0xE0 | (codepoint >> 12));
            out += static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (codepoint & 0x3F));
          }
          break;
        }
        default:
          return JsonParseStatus::kMalformed;
      }
      ++p_;
    } else if (static_cast<unsigned char>(c) < 0x20) {
      // Unescaped control character
      return JsonParseStatus::kMalformed;
    } else {
      out += c;
      ++p_;
    }
  }
  return JsonParseStatus::kUnexpectedEnd;
}

JsonParseStatus JsonParser::ParseNumber(JsonNode& out) {
  const char* start = p_;
  if (Peek() == '-') ++p_;
  if (AtEnd()) return JsonParseStatus::kMalformed;

  if (Peek() == '0') {
    ++p_;
  } else if (Peek() >= '1' && Peek() <= '9') {
    while (p_ < end_ && *p_ >= '0' && *p_ <= '9') ++p_;
  } else {
    return JsonParseStatus::kMalformed;
  }

  if (p_ < end_ && *p_ == '.') {
    ++p_;
    if (p_ >= end_ || *p_ < '0' || *p_ > '9') return JsonParseStatus::kMalformed;
    while (p_ < end_ && *p_ >= '0' && *p_ <= '9') ++p_;
  }

  if (p_ < end_ && (*p_ == 'e' || *p_ == 'E')) {
    ++p_;
    if (p_ < end_ && (*p_ == '+' || *p_ == '-')) ++p_;
    if (p_ >= end_ || *p_ < '0' || *p_ > '9') return JsonParseStatus::kMalformed;
    while (p_ < end_ && *p_ >= '0' && *p_ <= '9') ++p_;
  }

  out.type = JsonNodeType::kNumber;
  out.number_value = std::strtod(start, nullptr);
  return JsonParseStatus::kOk;
}

JsonParseStatus JsonParser::ParseArray(JsonNode& out) {
  if (!Consume('[')) return JsonParseStatus::kMalformed;
  out.type = JsonNodeType::kArray;
  ++depth_;
  if (depth_ > kMaxDepth) return JsonParseStatus::kTooDeep;

  SkipWhitespace();
  if (Consume(']')) {
    --depth_;
    return JsonParseStatus::kOk;
  }

  while (true) {
    JsonNode element;
    auto status = ParseValue(element);
    if (status != JsonParseStatus::kOk) return status;
    out.array_elements.push_back(std::move(element));

    SkipWhitespace();
    if (Consume(']')) break;
    if (!Consume(',')) return JsonParseStatus::kMalformed;
  }

  --depth_;
  return JsonParseStatus::kOk;
}

JsonParseStatus JsonParser::ParseObject(JsonNode& out) {
  if (!Consume('{')) return JsonParseStatus::kMalformed;
  out.type = JsonNodeType::kObject;
  ++depth_;
  if (depth_ > kMaxDepth) return JsonParseStatus::kTooDeep;

  SkipWhitespace();
  if (Consume('}')) {
    --depth_;
    return JsonParseStatus::kOk;
  }

  while (true) {
    SkipWhitespace();
    if (AtEnd() || Peek() != '"') return JsonParseStatus::kMalformed;
    std::string key;
    auto status = ParseString(key);
    if (status != JsonParseStatus::kOk) return status;

    if (!Consume(':')) return JsonParseStatus::kMalformed;

    JsonNode value;
    status = ParseValue(value);
    if (status != JsonParseStatus::kOk) return status;

    out.object_members.emplace(std::move(key), std::move(value));

    SkipWhitespace();
    if (Consume('}')) break;
    if (!Consume(',')) return JsonParseStatus::kMalformed;
  }

  --depth_;
  return JsonParseStatus::kOk;
}

}  // namespace loc
