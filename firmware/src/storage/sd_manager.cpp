#include "sd_manager.h"
#include "../config.h"
#if SD_USE_SPI
#include <SPI.h>
#include <SD.h>
#define SD_CARD SD
#else
#include <SD_MMC.h>
#define SD_CARD SD_MMC
#endif
#include <esp_heap_caps.h>  // heap_caps_get_largest_free_block (PSRAM headroom check)

static bool mounted = false;

// ── Mounting (per board) ────────────────────────────────────

#if SD_USE_SPI
// Own SPIClass on HSPI: TFT_eSPI uses VSPI, through the global `SPI` object
// that SD.begin() would otherwise pick by default.
static SPIClass sdSPI(HSPI);

static bool mountCard() {
    sdSPI.begin(PIN_SD_SCK, PIN_SD_MISO, PIN_SD_MOSI, PIN_SD_CS);
    if (SD.begin(PIN_SD_CS, sdSPI, SD_SPI_HZ)) return true;
    Serial.printf("[SD] No mount at %d MHz, retrying at %d MHz\n",
                  SD_SPI_HZ / 1000000, SD_SPI_HZ_SLOW / 1000000);
    return SD.begin(PIN_SD_CS, sdSPI, SD_SPI_HZ_SLOW);
}
#else
static bool mountCard() {
    // 1-bit SDMMC, not SPI — see board_esp32cam.h's SD Card block for why
    // PIN_SD_CLK/CMD/D0 aren't passed here: on classic ESP32 the SDMMC
    // peripheral's pins are fixed in the IOMUX (14/15/2), setPins() is a
    // GPIO-matrix-only API this chip doesn't support, so begin() just uses
    // the hardware default, which already matches those constants.
    //
    // ESP32-CAM: the onboard slot's DAT3 pin is wired to GPIO 13, which is
    // also the display's SCLK. A card that sees DAT3 (= its CS) LOW during
    // CMD0 drops into SPI mode and the SDMMC mount fails — and SPI mode-0
    // SCLK idles LOW once TFT_eSPI is up. So park GPIO 13 HIGH as a plain
    // GPIO for the mount, then hand it back to the VSPI clock TFT_eSPI uses.
    // (Afterwards the card is in SD mode and ignores DAT3 toggling; IDF
    // only drives DAT3 itself in 4-bit mode.) No display traffic can race
    // this: it runs in setup(), before the UI task exists.
    pinMode(PIN_TFT_SCLK, OUTPUT);
    digitalWrite(PIN_TFT_SCLK, HIGH);
    delay(2);
    bool ok = SD_MMC.begin("/sdcard", /*mode1bit=*/true);
    pinMatrixOutAttach(PIN_TFT_SCLK, VSPICLK_OUT_IDX, false, false);
    return ok;
}
#endif

// ── Public API ──────────────────────────────────────────────

bool Storage::init() {
    if (!mountCard()) {
        Serial.println("[SD] Mount FAILED");
        mounted = false;
        return false;
    }

    uint64_t totalBytes = SD_CARD.totalBytes() / (1024 * 1024);
    uint64_t usedBytes = SD_CARD.usedBytes() / (1024 * 1024);
    Serial.printf("[SD] Mounted — %llu MB used / %llu MB total\n", usedBytes, totalBytes);
    mounted = true;
    return true;
}

void Storage::end() {
    if (!mounted) return;
    mounted = false;
    SD_CARD.end();
}

fs::FS &Storage::fs() {
    return SD_CARD;
}

bool Storage::isMounted() {
    return mounted;
}

// ── Song path pool (PSRAM) ──────────────────────────────────
//
// Song paths are packed end to end into 8KB PSRAM chunks instead of one
// String each (a String's buffer is under 4KB, so it would stay internal).
// Two pools: each scan fills the one the live list is NOT using, so the
// previous list's paths stay valid until the scan after next. Readers of the
// old list (audio task mid-stop, UI change caches) can never see freed memory.

struct PathChunk {
    PathChunk *next;
    size_t used;
    char data[];
};
static const size_t PATH_CHUNK_BYTES = 8 * 1024;

struct PathPool {
    PathChunk *head = nullptr;
    size_t bytes = 0;   // chunk bytes held, for the heap report

    void reset() {
        while (head) {
            PathChunk *n = head->next;
            heap_caps_free(head);
            head = n;
        }
        bytes = 0;
    }

    const char *add(const char *s) {
        size_t len = strlen(s) + 1;
        size_t cap = PATH_CHUNK_BYTES - sizeof(PathChunk);
        if (len > cap) return nullptr;   // FAT paths are far shorter
        if (!head || head->used + len > cap) {
            PathChunk *c = (PathChunk *)heap_caps_malloc(PATH_CHUNK_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            if (!c) c = (PathChunk *)heap_caps_malloc(PATH_CHUNK_BYTES, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
            if (!c) return nullptr;
            c->next = head;
            c->used = 0;
            head = c;
            bytes += PATH_CHUNK_BYTES;
        }
        char *dst = head->data + head->used;
        memcpy(dst, s, len);
        head->used += len;
        return dst;
    }
};
static PathPool pathPools[2];
static int livePool = 0;

// ── Recursive MP3 scanner ───────────────────────────────────

// Reads directory entries only (getNextFileName). Opening every file and then
// asking for its .art walks the whole directory again for each song, which
// takes minutes with hundreds of songs in one folder.
static void scanDir(File dir, SongList &songs, SongList &arts, PathPool &pool) {
    while (songs.size() < MAX_SONGS) {          // library cap
        bool isDir = false;
        String path = dir.getNextFileName(&isDir);
        if (path.length() == 0) break;

        if (isDir) {
            File sub = SD_CARD.open(path);
            if (sub) scanDir(sub, songs, arts, pool);
            continue;
        }
        size_t n = path.length();
        const char *ext = n > 4 ? path.c_str() + n - 4 : "";
        bool mp3 = strcasecmp(ext, ".mp3") == 0;
        if (!mp3 && strcasecmp(ext, ".art") != 0) continue;

        const char *kept = pool.add(path.c_str());
        if (!kept) {
            Serial.println("[SD] Path pool allocation failed, library truncated");
            break;
        }
        (mp3 ? songs : arts).push_back(SongInfo{kept, false});
    }
}

// Order by path without the 4-letter extension, as FAT compares names
static bool stemLess(const SongInfo &a, const SongInfo &b) {
    size_t la = strlen(a.filepath) - 4, lb = strlen(b.filepath) - 4;
    int c = strncasecmp(a.filepath, b.filepath, la < lb ? la : lb);
    return c != 0 ? c < 0 : la < lb;
}

// Title = basename without ".mp3": pointer into the path, plus length.
static const char *titleSpan(const char *path, size_t &len) {
    const char *slash = strrchr(path, '/');
    const char *base = slash ? slash + 1 : path;
    size_t n = strlen(base);
    len = n >= 4 ? n - 4 : n;
    return base;
}

#ifndef SYNTH_SONGS
#define SYNTH_SONGS 0
#endif

SongList Storage::scanMusic(const char *rootPath) {
    SongList songs;
    int poolIdx = livePool ^ 1;
    PathPool &pool = pathPools[poolIdx];
    pool.reset();
    songs.reserve(MAX_SONGS);   // one PSRAM block, no regrowth

    File root = SD_CARD.open(rootPath);
    if (!root || !root.isDirectory()) {
        Serial.println("[SD] Failed to open root directory");
        livePool = poolIdx;
        return songs;
    }

    SongList arts;
    scanDir(root, songs, arts, pool);
    root.close();
    std::sort(arts.begin(), arts.end(), stemLess);
    for (SongInfo &s : songs) s.hasArt = std::binary_search(arts.begin(), arts.end(), s, stemLess);

#if SYNTH_SONGS > 0
    // Debug builds only (-DSYNTH_SONGS=N): pad the library with fake entries
    // so memory can be measured at N songs without a card that holds them.
    // They sort after real songs and fail to open if played.
    size_t real = songs.size();
    char fake[96];
    while (songs.size() < (size_t)SYNTH_SONGS && songs.size() < MAX_SONGS) {
        snprintf(fake, sizeof(fake), "/zz_synthetic/Synthetic Artist - Synthetic Song Title %03u.mp3",
                 (unsigned)songs.size());
        const char *path = pool.add(fake);
        if (!path) break;
        songs.push_back(SongInfo{path, false});
    }
    Serial.printf("[SD] SYNTH_SONGS: %u real + %u synthetic entries\n",
                  (unsigned)real, (unsigned)(songs.size() - real));
#endif

    // Sort alphabetically by title, compared in place (no String per
    // comparison). Same order as comparing the title Strings.
    std::sort(songs.begin(), songs.end(), [](const SongInfo &a, const SongInfo &b) {
        size_t la, lb;
        const char *ta = titleSpan(a.filepath, la);
        const char *tb = titleSpan(b.filepath, lb);
        int c = memcmp(ta, tb, la < lb ? la : lb);
        return c != 0 ? c < 0 : la < lb;
    });

    livePool = poolIdx;
    Serial.printf("[SD] Loaded %d MP3 files (cap %d), paths %u B in PSRAM pool\n",
                  songs.size(), MAX_SONGS, (unsigned)pool.bytes);
    return songs;
}

String Storage::songTitle(const SongInfo &song) {
    size_t len;
    const char *t = titleSpan(song.filepath, len);
    String s;
    s.concat(t, len);
    return s;
}

// Folders SD cards commonly grow on their own — never worth listing as a
// playlist.
static bool isJunkFolder(const String &name) {
    return name == "System Volume Information" || name.startsWith(".");
}

std::vector<PlaylistInfo> Storage::scanPlaylists(const char *rootPath) {
    std::vector<PlaylistInfo> lists;

    PlaylistInfo all;
    all.name = "All Songs";
    all.path = rootPath;
    lists.push_back(all);

    File root = SD_CARD.open(rootPath);
    if (!root || !root.isDirectory()) {
        Serial.println("[SD] scanPlaylists: failed to open root directory");
        return lists;
    }

    while (lists.size() < MAX_PLAYLISTS) {
        File entry = root.openNextFile();
        if (!entry) break;

        if (entry.isDirectory()) {
            String name = String(entry.name());
            if (!isJunkFolder(name)) {
                PlaylistInfo pl;
                pl.name = name;
                pl.path = String(entry.path());
                lists.push_back(pl);
            }
        }
        entry.close();
    }
    root.close();

    // Keep "All Songs" first, sort the folder playlists alphabetically
    std::sort(lists.begin() + 1, lists.end(), [](const PlaylistInfo &a, const PlaylistInfo &b) {
        return a.name < b.name;
    });

    Serial.printf("[SD] Found %d playlist(s) (cap %d)\n", lists.size(), MAX_PLAYLISTS);
    return lists;
}

uint8_t* Storage::loadArtFile(const String &mp3Path, size_t &outSize) {
    String artPath = mp3Path.substring(0, mp3Path.length() - 4) + ".art";

    File f = SD_CARD.open(artPath, FILE_READ);
    if (!f) {
        Serial.printf("[SD] No art file at %s\n", artPath.c_str());
        outSize = 0;
        return nullptr;
    }

    outSize = f.size();
    // Refuse art larger than the display can use (see ART_MAX_SIDE) — bounds
    // the buffer regardless of which heap it lands in
    if (outSize == 0 || outSize > ART_MAX_BYTES) {
        Serial.printf("[SD] Art too large (%u bytes, max %u): %s\n",
                      (unsigned)outSize, (unsigned)ART_MAX_BYTES, artPath.c_str());
        f.close();
        outSize = 0;
        return nullptr;
    }
    // Skip art when memory is tight rather than squeeze it in: a missing
    // cover degrades gracefully, but leaving the UI/decoder without working
    // memory crashes (LVGL does not check its own allocations). Art buffers
    // are always well over the 4KB CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL
    // threshold (min is 90x90x2=16.2KB), so malloc() below lands in PSRAM —
    // the guard must check PSRAM headroom, not internal SRAM. Checking
    // ESP.getMaxAllocHeap() (internal-only) here was a leftover from the
    // no-PSRAM WROOM-32 and would reject every art load on this board: the
    // internal heap sits around ~80-90KB after BT+SD, which is below what a
    // 240x240 (112.5KB) art buffer needs even though PSRAM has ~4MB free.
    size_t psramLargest = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
    if (psramLargest < outSize + 8 * 1024) {
        Serial.printf("[SD] Skipping art, PSRAM too tight (largest=%u need=%u+8K): %s\n",
                      (unsigned)psramLargest, (unsigned)outSize, artPath.c_str());
        f.close();
        outSize = 0;
        return nullptr;
    }
    uint8_t *buf = (uint8_t *)malloc(outSize);

    if (buf) {
        // In small reads: each one holds the card, and the decoder needs it
        // back well within the ~58ms the Bluetooth buffer lasts
        for (size_t at = 0; at < outSize; at += 4096) {
            f.read(buf + at, outSize - at < 4096 ? outSize - at : 4096);
        }
    } else {
        Serial.printf("[SD] malloc(%u) failed loading %s (psram largest=%u)\n",
                      (unsigned)outSize, artPath.c_str(), (unsigned)psramLargest);
        outSize = 0;
    }

    f.close();
    return buf;
}
