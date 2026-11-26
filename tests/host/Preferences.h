// In-memory substitute for ESP32 NVS used only by the host regression test.
#pragma once
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <vector>
struct Preferences {
  static inline std::map<std::string, std::vector<uint8_t>> records;
  static inline bool failWrite = false;
  bool begin(const char *, bool) { return true; }
  bool isKey(const char *key) { return records.count(key); }
  size_t putBytes(const char *key, const void *src, size_t n) {
    if (failWrite) return 0;
    auto p = static_cast<const uint8_t *>(src);
    records[key] = {p, p + n};
    return n;
  }
  size_t getBytes(const char *key, void *dst, size_t n) {
    auto &v = records.at(key);
    if (v.size() > n) return 0;
    memcpy(dst, v.data(), v.size());
    return v.size();
  }
};
struct TestSerial {
  explicit operator bool() const { return false; }
  void println(const char *) {}
  void printf(const char *, ...) {}
};
inline TestSerial Serial;
