#pragma once
/* Files that exist only as a length and a read position */
#include <Arduino.h>

#define FILE_READ "r"

class File {
public:
    File() {}
    explicit File(size_t n) : len(n), open(true) {}
    operator bool() const { return open; }
    size_t size() const { return len; }
    size_t position() const { return pos; }
    int available() const { return (int)(len - pos); }
    bool seek(size_t p) { pos = p; return true; }
    size_t read(uint8_t *d, size_t n) {
        if (n > len - pos) n = len - pos;
        memset(d, 0, n);
        pos += n;
        return n;
    }
    void close() { open = false; }

private:
    size_t len = 0, pos = 0;
    bool open = false;
};

namespace fs {
class FS {
public:
    File open(const char *path, const char *mode);      /* host_player.cpp */
};
}  // namespace fs
