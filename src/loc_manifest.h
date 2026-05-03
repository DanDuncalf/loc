#pragma once

#include "loc_schema.h"
#include <sstream>
#include <string>

namespace loc {

class JsonWriter {
 public:
  JsonWriter();
  void BeginObject();
  void BeginObject(const char* key);
  void EndObject();
  void BeginArray(const char* key);
  void EndArray();
  void WriteKeyValue(const char* key, const char* value);
  void WriteKeyValue(const char* key, uint64_t value);
  void WriteKeyValue(const char* key, int64_t value);
  void WriteKeyValue(const char* key, uint32_t value);
  void WriteKeyValue(const char* key, int32_t value);
  void WriteKeyValue(const char* key, bool value);
  void WriteRaw(const char* raw);
  std::string Str() const;

 private:
  std::ostringstream oss_;
  int indent_ = 0;
  bool first_in_container_ = true;
  void WriteIndent();
  void WriteComma();
};

bool WriteManifest(const std::string& path, const ManifestSummary& manifest);

}  // namespace loc
