#pragma once

#include <cstdint>
#include <cstddef>
#include <string>
#include <unordered_map>
#include <vector>

namespace loc {

enum class JsonNodeType { kNull, kBool, kNumber, kString, kArray, kObject };

enum class JsonParseStatus {
  kOk,
  kOversized,
  kTooDeep,
  kMalformed,
  kUnexpectedEnd
};

struct JsonNode {
  JsonNodeType type = JsonNodeType::kNull;
  bool bool_value = false;
  double number_value = 0.0;
  std::string string_value;
  std::vector<JsonNode> array_elements;
  std::unordered_map<std::string, JsonNode> object_members;

  bool IsString() const { return type == JsonNodeType::kString; }
  bool IsBool() const { return type == JsonNodeType::kBool; }
  bool IsNumber() const { return type == JsonNodeType::kNumber; }
  bool IsArray() const { return type == JsonNodeType::kArray; }
  bool IsObject() const { return type == JsonNodeType::kObject; }
  bool IsNull() const { return type == JsonNodeType::kNull; }

  const char* AsString() const {
    return type == JsonNodeType::kString ? string_value.c_str() : nullptr;
  }
  bool AsBool() const { return type == JsonNodeType::kBool ? bool_value : false; }
  double AsNumber() const { return type == JsonNodeType::kNumber ? number_value : 0.0; }
  uint32_t AsUint32() const;
  uint64_t AsUint64() const;

  const JsonNode* Get(const char* key) const {
    if (type != JsonNodeType::kObject) return nullptr;
    auto it = object_members.find(key);
    return it != object_members.end() ? &it->second : nullptr;
  }
};

class JsonParser {
 public:
  static constexpr size_t kMaxInputSize = 64 * 1024;
  static constexpr size_t kMaxDepth = 32;

  static JsonParseStatus Parse(const std::string& input, JsonNode& out);

 private:
  const char* p_ = nullptr;
  const char* end_ = nullptr;
  size_t depth_ = 0;

  JsonParseStatus ParseValue(JsonNode& out);
  JsonParseStatus ParseString(std::string& out);
  JsonParseStatus ParseNumber(JsonNode& out);
  JsonParseStatus ParseArray(JsonNode& out);
  JsonParseStatus ParseObject(JsonNode& out);

  void SkipWhitespace();
  bool Consume(char c);
  bool AtEnd() const { return p_ >= end_; }
  char Peek() const { return AtEnd() ? '\0' : *p_; }
};

}  // namespace loc
