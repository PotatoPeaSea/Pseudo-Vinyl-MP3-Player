#pragma once
#include <Arduino.h>
#include <vector>
#include "sd_manager.h"

/**
 * The whole card, scanned once at boot and never changed afterwards.
 *
 * Every playlist is its own SongList, filtered from that one scan by folder.
 * A SongInfo is 8 bytes and points into the shared path pool, and each song
 * is in at most two lists ("All Songs" and its folder), so this costs almost
 * nothing. In return:
 *   - opening a playlist reads nothing from the card, so it cannot disturb
 *     the song being streamed from it;
 *   - the list being browsed and the list being played are separate objects,
 *     so browsing cannot stop or change the music;
 *   - the lists and every SongInfo pointer stay valid until power-off, so the
 *     UI, input and audio tasks can hold them without locking.
 *
 * A card swapped while running is not noticed (it was not before either).
 */
namespace Library {
    /// Scan the card. Call once from setup(), before the tasks start.
    void build();

    /// "All Songs" plus one entry per top-level folder that holds music
    int playlistCount();
    const char *playlistName(int pl);
    const SongList &songs(int pl);      // pl out of range: an empty list

    /// Which playlist a list is, -1 if none (for AudioMgr::currentList)
    int indexOf(const SongList *list);

    /// Split a file name into what to show. Understands "NN - Title" (the sync
    /// tool; no artist) and "Artist - Title". artist is "" if unknown.
    void describe(const SongInfo &song, String &title, String &artist);

    /// Top-level folder the song is in, "" for a file in the card's root
    String folder(const SongInfo &song);
}
