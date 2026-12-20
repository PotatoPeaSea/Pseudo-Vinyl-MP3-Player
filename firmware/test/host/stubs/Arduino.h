#pragma once
/* Just enough Arduino for the host build (see ../run.sh). C part first:
 * LVGL's tick includes this from plain C. */
#include <stdint.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
uint32_t millis(void);      /* fake clock, host_player.cpp */
#ifdef __cplusplus
}

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#define PI 3.1415926535897932384626433832795
#define constrain(v, lo, hi) ((v) < (lo) ? (lo) : ((v) > (hi) ? (hi) : (v)))

inline long random(long lo, long hi) { return lo + rand() % (hi - lo); }

inline size_t strlcpy(char *d, const char *s, size_t n) {
    size_t l = strlen(s);
    if (n) {
        size_t c = l < n - 1 ? l : n - 1;
        memcpy(d, s, c);
        d[c] = 0;
    }
    return l;
}

class String {
public:
    String() {}
    String(const char *c) : s(c ? c : "") {}
    size_t length() const { return s.size(); }
    const char *c_str() const { return s.c_str(); }
    bool concat(const char *c, size_t n) { s.append(c, n); return true; }
    int indexOf(const char *c) const {
        size_t p = s.find(c);
        return p == std::string::npos ? -1 : (int)p;
    }
    String substring(size_t a) const { return String(s.substr(a).c_str()); }
    String substring(size_t a, size_t b) const { return String(s.substr(a, b - a).c_str()); }
    String operator+(const char *c) const { return String((s + c).c_str()); }
    bool operator==(const String &o) const { return s == o.s; }
    bool operator==(const char *o) const { return s == o; }
    bool operator!=(const String &o) const { return s != o.s; }
    bool operator<(const String &o) const { return s < o.s; }

private:
    std::string s;
};

class Print {
public:
    virtual ~Print() {}
    virtual size_t write(uint8_t c) = 0;
    virtual size_t write(const uint8_t *d, size_t n) = 0;
};

struct SerialStub {
    void printf(const char *f, ...) {
        if (!verbose) return;
        va_list a;
        va_start(a, f);
        vprintf(f, a);
        va_end(a);
    }
    void println(const char *t = "") { if (verbose) puts(t); }
    void print(const char *t) { if (verbose) fputs(t, stdout); }
    bool verbose = false;
};
extern SerialStub Serial;

struct EspStub {
    unsigned getFreeHeap() { return 0; }
    unsigned getMaxAllocHeap() { return 0; }
};
extern EspStub ESP;

/* FreeRTOS: the host runs the tasks in turn on one thread */
struct portMUX_TYPE { int x; };
#define portMUX_INITIALIZER_UNLOCKED {0}
#define portENTER_CRITICAL(m) (void)(m)
#define portEXIT_CRITICAL(m) (void)(m)
#define pdMS_TO_TICKS(x) (x)
inline void vTaskDelay(int) {}
#endif
