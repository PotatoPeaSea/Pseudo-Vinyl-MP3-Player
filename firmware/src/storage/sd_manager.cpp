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

fs::FS &Storage::fs() {
    return SD_CARD;
}

bool Storage::isMounted() {
    return mounted;
}

// ── Recursive MP3 scanner ───────────────────────────────────

static void scanDir(File dir, std::vector<SongInfo> &songs) {
    while (true) {
        if (songs.size() >= MAX_SONGS) break;   // heap-limited library cap

        File entry = dir.openNextFile();
        if (!entry) break;

        if (entry.isDirectory()) {
            scanDir(entry, songs);
        } else {
            String name = entry.name();
            // Check for .mp3 extension (case-insensitive)
            if (name.length() > 4) {
                String ext = name.substring(name.length() - 4);
                ext.toLowerCase();
                if (ext == ".mp3") {
                    SongInfo info;
                    info.filepath = String(entry.path());

                    // Check for .art file
                    String artPath = info.filepath.substring(0, info.filepath.length() - 4) + ".art";
                    info.hasArt = SD_CARD.exists(artPath);

                    songs.push_back(info);
                }
            }
        }
        entry.close();
    }
}

std::vector<SongInfo> Storage::scanMusic(const char *rootPath) {
    std::vector<SongInfo> songs;

    File root = SD_CARD.open(rootPath);
    if (!root || !root.isDirectory()) {
        Serial.println("[SD] Failed to open root directory");
        return songs;
    }

    scanDir(root, songs);
    root.close();

    // Sort alphabetically by title (derived per comparison — slower, but
    // avoids storing a title String per song)
    std::sort(songs.begin(), songs.end(), [](const SongInfo &a, const SongInfo &b) {
        return Storage::songTitle(a) < Storage::songTitle(b);
    });

    Serial.printf("[SD] Loaded %d MP3 files (cap %d)\n", songs.size(), MAX_SONGS);
    return songs;
}

String Storage::songTitle(const SongInfo &song) {
    int lastSlash = song.filepath.lastIndexOf('/');
    String basename = song.filepath.substring(lastSlash + 1);
    return basename.substring(0, basename.length() - 4);   // strip ".mp3"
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
        f.read(buf, outSize);
    } else {
        Serial.printf("[SD] malloc(%u) failed loading %s (psram largest=%u)\n",
                      (unsigned)outSize, artPath.c_str(), (unsigned)psramLargest);
        outSize = 0;
    }

    f.close();
    return buf;
}
