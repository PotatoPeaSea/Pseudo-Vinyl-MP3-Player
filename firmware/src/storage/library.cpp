#include "library.h"
#include "../config.h"
#include <algorithm>

static std::vector<PlaylistInfo> names;
static std::vector<SongList> lists;     // filled in build(), then read-only
static const SongList none;

// Title part of the file name: skips "NN - " if there is one
static const char *titleStart(const char *path, size_t &len, bool &numbered) {
    const char *slash = strrchr(path, '/');
    const char *s = slash ? slash + 1 : path;
    size_t n = strlen(s);
    n = n >= 4 ? n - 4 : n;             // ".mp3"
    size_t d = 0;
    while (d < n && d < 3 && isdigit((unsigned char)s[d])) d++;
    numbered = d > 0 && n > d + 3 && strncmp(s + d, " - ", 3) == 0;
    if (numbered) {
        s += d + 3;
        n -= d + 3;
    }
    len = n;
    return s;
}

static bool titleLess(const SongInfo &a, const SongInfo &b) {
    size_t la, lb;
    bool num;
    const char *ta = titleStart(a.filepath, la, num), *tb = titleStart(b.filepath, lb, num);
    int c = strncasecmp(ta, tb, la < lb ? la : lb);
    return c != 0 ? c < 0 : la < lb;
}

void Library::build() {
    names.clear();
    lists.clear();
    std::vector<PlaylistInfo> found = Storage::scanPlaylists("/");
    SongList all = Storage::scanMusic("/");     // sorted by file name

    names.reserve(found.size());
    lists.reserve(found.size());                // no moves later: pointers are handed out
    names.push_back(found[0]);
    lists.push_back(SongList());
    for (size_t i = 1; i < found.size(); i++) {
        const String prefix = found[i].path + "/";
        SongList part;
        size_t n = 0;
        for (const SongInfo &s : all) n += strncmp(s.filepath, prefix.c_str(), prefix.length()) == 0;
        if (n == 0) continue;                   // a folder without music
        part.reserve(n);
        for (const SongInfo &s : all) {
            if (strncmp(s.filepath, prefix.c_str(), prefix.length()) == 0) part.push_back(s);
        }
        names.push_back(found[i]);
        lists.push_back(std::move(part));       // keeps the file order: "01 - ", "02 - "
    }
    // Across folders the track numbers mean nothing: A to Z by title
    std::sort(all.begin(), all.end(), titleLess);
    lists[0] = std::move(all);
    Serial.printf("[Library] %u songs, %u playlists\n", (unsigned)lists[0].size(), (unsigned)lists.size());
}

int Library::playlistCount() {
    return (int)lists.size();
}

const char *Library::playlistName(int pl) {
    return pl >= 0 && pl < (int)names.size() ? names[pl].name.c_str() : "";
}

const SongList &Library::songs(int pl) {
    return pl >= 0 && pl < (int)lists.size() ? lists[pl] : none;
}

int Library::indexOf(const SongList *list) {
    for (size_t i = 0; i < lists.size(); i++) {
        if (&lists[i] == list) return (int)i;
    }
    return -1;
}

void Library::describe(const SongInfo &song, String &title, String &artist) {
    size_t len;
    bool numbered;
    const char *t = titleStart(song.filepath, len, numbered);
    title = "";
    artist = "";
    title.concat(t, len);
    // "Title - Remastered" is common, so only split names the sync tool did
    // not number: those never carry an artist.
    int cut = numbered ? -1 : title.indexOf(" - ");
    if (cut > 0 && cut + 3 < (int)title.length()) {
        artist = title.substring(0, cut);
        title = title.substring(cut + 3);
    }
}

String Library::folder(const SongInfo &song) {
    const char *p = song.filepath[0] == '/' ? song.filepath + 1 : song.filepath;
    const char *slash = strchr(p, '/');
    String s;
    if (slash) s.concat(p, slash - p);
    return s;
}
