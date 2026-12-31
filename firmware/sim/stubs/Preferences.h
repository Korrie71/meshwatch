#pragma once
#include <string>
struct PString { std::string s; const char* c_str() const { return s.c_str(); }
  void toCharArray(char* o, int n) const { int i = 0; for (; i < n - 1 && i < (int)s.size(); i++) o[i] = s[i]; o[i] = 0; } };
struct Preferences {
  void putBool(const char*, bool) {} void putUInt(const char*, uint32_t) {} void putUChar(const char*, uint8_t) {}
  void putUShort(const char*, uint16_t) {} void putBytes(const char*, const void*, size_t) {} void remove(const char*) {}
  void putString(const char*, const char*) {} void putString(const char*, PString) {}
  bool getBool(const char*, bool d) { return d; } uint32_t getUInt(const char*, uint32_t d) { return d; }
  uint8_t getUChar(const char*, uint8_t d) { return d; } uint16_t getUShort(const char*, uint16_t d) { return d; }
  size_t getBytesLength(const char*) { return 0; } size_t getBytes(const char*, void*, size_t) { return 0; }
  PString getString(const char*, const char* d) { return PString{d}; }
};
