#pragma once
/* NVS in memory, counting writes */
#include <Arduino.h>
#include <map>

struct NvsStub {
    std::map<std::string, std::string> data;
    int writes = 0;
};
extern NvsStub nvs;

class Preferences {
public:
    void begin(const char *name, bool) { ns = std::string(name) + "/"; }
    uint8_t getUChar(const char *k, uint8_t d) { return has(k) ? (uint8_t)atoi(nvs.data[ns + k].c_str()) : d; }
    uint16_t getUShort(const char *k, uint16_t d) { return has(k) ? (uint16_t)atoi(nvs.data[ns + k].c_str()) : d; }
    bool getBool(const char *k, bool d) { return getUChar(k, d) != 0; }
    String getString(const char *k, const char *d) { return has(k) ? String(nvs.data[ns + k].c_str()) : String(d); }
    bool isKey(const char *k) { return has(k); }
    void putUChar(const char *k, uint8_t v) { put(k, std::to_string((int)v)); }
    void putUShort(const char *k, uint16_t v) { put(k, std::to_string((int)v)); }
    void putBool(const char *k, bool v) { put(k, v ? "1" : "0"); }
    void putString(const char *k, const String &v) { put(k, v.c_str()); }

private:
    bool has(const char *k) { return nvs.data.count(ns + k) != 0; }
    void put(const char *k, const std::string &v) { nvs.data[ns + k] = v; nvs.writes++; }
    std::string ns;
};
