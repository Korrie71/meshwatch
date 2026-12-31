#pragma once
struct Preferences {
  void putBool(const char*, bool) {} void putUInt(const char*, uint32_t) {} void putUChar(const char*, uint8_t) {}
  void putUShort(const char*, uint16_t) {} void putBytes(const char*, const void*, size_t) {} void remove(const char*) {}
};
