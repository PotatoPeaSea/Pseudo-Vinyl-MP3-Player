"""
Orchestrates the full per-playlist sync:

    Spotify metadata  ->  YouTube match  ->  download MP3  ->  write tags
                      ->  write .art sibling  ->  ready-to-copy folder tree

All cap enforcement lives here (and is mirrored in the GUI) so a run is
auditable: every skip — no YouTube match, over the 100-song cap, download
failure — is reported through on_log, never silent.
"""

import os
import sys
import threading
from dataclasses import dataclass, field
from pathlib import Path
from typing import Callable, List, Optional

from . import naming
from . import spotify_client
from . import youtube_search
from . import youtube_download
from . import tagger
from .limits import MAX_SONGS_PER_PLAYLIST, ART_SIZE

# prescale_art.py lives in the parent tools/prescale_art/ directory. It's a
# top-level module when the app runs from there; add that dir to sys.path as a
# fallback so the pipeline also imports cleanly when driven from elsewhere.
try:
    from prescale_art import resize_and_crop, image_to_rgb565_bytes
except ImportError:  # pragma: no cover - path fallback
    sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
    from prescale_art import resize_and_crop, image_to_rgb565_bytes


ART_EXTENSION = ".art"
MP3_EXTENSION = ".mp3"

# Songs processed at once. Most of a song's time is YouTube lookup and ffmpeg,
# so this scales well; much higher risks YouTube throttling (HTTP 429/403).
PARALLEL_SONGS = 4


@dataclass
class PlaylistResult:
    name: str
    folder: str
    synced: int = 0
    skipped_no_match: int = 0
    skipped_error: int = 0
    skipped_over_cap: int = 0


@dataclass
class SyncSummary:
    playlists: List[PlaylistResult] = field(default_factory=list)
    cancelled: bool = False

    @property
    def total_synced(self) -> int:
        return sum(p.synced for p in self.playlists)


# Progress phases reported via on_track_progress(..., phase=...).
PHASE_SEARCH = "searching"
PHASE_PREPARE = "preparing"        # YouTube lookup before any bytes arrive
PHASE_DOWNLOAD = "downloading"
PHASE_CONVERT = "converting"
PHASE_TAG = "tagging"
PHASE_ART = "art"
PHASE_DONE = "done"                # always sent last, even for a skipped song


def _noop(*_args, **_kwargs):
    pass


def _write_art_file(art_bytes: bytes, art_path: Path) -> bool:
    """
    Convert cover bytes to a firmware-ready .art (raw RGB565, ART_SIZE square)
    and write it next to the MP3. Returns True on success. Art is optional —
    failure here is logged by the caller, never fatal to the track.
    """
    img = resize_and_crop(art_bytes, size=ART_SIZE)
    rgb565 = image_to_rgb565_bytes(img)
    art_path.write_bytes(rgb565)
    return True


def _apply_video_metadata(track, info, index, mp3_path, width=2):
    """
    For direct-source tracks (YouTube Music), upgrade the flat playlist
    metadata with the downloaded video's full info — real track/artist/album
    names and the cover thumbnail — and rename the MP3 if the title changed.
    """
    from dataclasses import replace
    from .ytmusic_source import clean_artist

    artists = info.get("artists") or []
    track = replace(
        track,
        title=info.get("track") or track.title,
        artist=(artists[0] if artists else None)
        or clean_artist(info.get("artist")) or track.artist,
        album=info.get("album") or track.album,
        art_url=track.art_url or info.get("thumbnail"),
    )
    new_path = mp3_path.with_name(
        naming.track_filename(index, track.title, MP3_EXTENSION, width)
    )
    if new_path != mp3_path and not new_path.exists():
        mp3_path.replace(new_path)
        mp3_path = new_path
    return track, mp3_path


def _sync_one_track(
    track,
    index: int,
    folder: Path,
    on_track_progress,
    on_log,
    is_cancelled,
    result: PlaylistResult,
    width: int = 2,
) -> None:
    label = f"{track.artist} — {track.title}"

    if track.source_url:
        # Source already names the exact video (YouTube Music) — no search.
        video_url = track.source_url
    else:
        on_track_progress(index, PHASE_SEARCH, track.title)
        match = youtube_search.find_match(track)
        if match is None:
            on_log(f"  ⚠ No acceptable YouTube match for {label} — skipped.")
            result.skipped_no_match += 1
            return
        video_url = match.url

    if is_cancelled():
        return

    mp3_name = naming.track_filename(index, track.title, MP3_EXTENSION, width)
    mp3_path = folder / mp3_name
    art_path = mp3_path.with_suffix(ART_EXTENSION)

    def download_progress(frac):
        if frac >= 1.0:
            on_track_progress(index, PHASE_CONVERT, track.title)
        else:
            on_track_progress(index, PHASE_DOWNLOAD, track.title, frac)

    info = {}
    try:
        on_track_progress(index, PHASE_PREPARE, track.title)
        youtube_download.download_audio(
            video_url,
            mp3_path,
            on_progress=download_progress,
            info_out=info,
        )
    except youtube_download.FfmpegMissingError:
        raise  # fatal for the whole run — let the caller stop and report
    except youtube_download.DownloadError as e:
        on_log(f"  ⚠ Download failed for {label}: {e} — skipped.")
        result.skipped_error += 1
        return

    if is_cancelled():
        return

    if track.source_url:
        track, mp3_path = _apply_video_metadata(
            track, info, index, mp3_path, width
        )
        mp3_name = mp3_path.name
        art_path = mp3_path.with_suffix(ART_EXTENSION)
        label = f"{track.artist} — {track.title}"

    # Fetch art once; reuse the same bytes for both the ID3 APIC tag and the
    # .art sibling (no re-extraction from the finished MP3).
    art_bytes = tagger.fetch_art_bytes(track.art_url)

    on_track_progress(index, PHASE_TAG, track.title)
    try:
        tagger.write_tags(
            mp3_path, track.title, track.artist, track.album, art_bytes
        )
    except Exception as e:
        on_log(f"  ⚠ Tagging failed for {label}: {e} (audio still saved).")

    if art_bytes:
        on_track_progress(index, PHASE_ART, track.title)
        try:
            _write_art_file(art_bytes, art_path)
        except Exception as e:
            on_log(f"  ⚠ Album-art conversion failed for {label}: {e} "
                   f"(song will show the default label on-device).")
    else:
        on_log(f"  ⚠ No album art available for {label} "
               f"(default label on-device).")

    on_log(f"  ✓ {mp3_name}")
    result.synced += 1


def _sync_one_playlist(
    fetch_tracks,
    playlist,
    playlist_pos: int,
    playlist_total: int,
    output_root: Path,
    on_track_progress,
    on_log,
    is_cancelled,
) -> PlaylistResult:
    folder_name = naming.sanitize_playlist_name(playlist.name, playlist_pos)
    folder = output_root / folder_name
    folder.mkdir(parents=True, exist_ok=True)
    result = PlaylistResult(name=playlist.name, folder=folder_name)

    on_log(f"\n▶ Playlist {playlist_pos}/{playlist_total}: "
           f"{playlist.name!r} → {folder_name}/")

    tracks = fetch_tracks(playlist, on_log)

    if len(tracks) > MAX_SONGS_PER_PLAYLIST:
        over = len(tracks) - MAX_SONGS_PER_PLAYLIST
        on_log(f"  ⚠ Playlist has {len(tracks)} tracks; the device caps a "
               f"folder at {MAX_SONGS_PER_PLAYLIST}. Syncing the first "
               f"{MAX_SONGS_PER_PLAYLIST}, skipping {over} (in playlist order).")
        result.skipped_over_cap = over
        tracks = tracks[:MAX_SONGS_PER_PLAYLIST]

    def track_progress(track_index, phase, title, frac=None):
        on_track_progress(
            playlist_pos, playlist_total,
            track_index, len(tracks),
            title, phase, frac,
        )

    width = max(2, len(str(len(tracks))))  # 3 digits once there are 100
    def sync_track(i, track):
        # Own result per song, merged under the lock: += isn't thread-safe.
        one = PlaylistResult(name=playlist.name, folder=folder_name)
        try:
            _sync_one_track(
                track, i, folder, track_progress, on_log, is_cancelled, one,
                width,
            )
        finally:
            track_progress(i, PHASE_DONE, track.title)
            with lock:
                result.synced += one.synced
                result.skipped_no_match += one.skipped_no_match
                result.skipped_error += one.skipped_error

    lock = threading.Lock()
    queue = iter(enumerate(tracks, start=1))
    errors = []

    def worker():
        while not is_cancelled():
            with lock:
                item = None if errors else next(queue, None)
            if item is None:
                return
            try:
                sync_track(*item)
            except Exception as e:      # fatal: stop handing out songs
                with lock:
                    errors.append(e)

    # Daemon threads, not ThreadPoolExecutor: the executor is joined at exit,
    # which would keep downloading after the window is closed.
    workers = [threading.Thread(target=worker, daemon=True)
               for _ in range(min(PARALLEL_SONGS, len(tracks)))]
    for w in workers:
        w.start()
    for w in workers:
        w.join()
    if errors:
        raise errors[0]

    return result


def sync_playlists(
    sp,
    selected_playlists: List[spotify_client.PlaylistSummary],
    output_root,
    on_track_progress: Optional[Callable] = None,
    on_log: Optional[Callable[[str], None]] = None,
    is_cancelled: Optional[Callable[[], bool]] = None,
    fetch_tracks: Optional[Callable] = None,
) -> SyncSummary:
    """
    Sync each selected playlist into output_root/<sanitized name>/.

    Callbacks (all optional):
      on_track_progress(playlist_pos, playlist_total, track_index,
                        track_total, title, phase, frac)
      on_log(message)
      is_cancelled() -> bool   # polled between tracks/playlists

    PARALLEL_SONGS songs run at once, so on_track_progress, on_log and
    is_cancelled are called from several threads, with songs interleaved.

      fetch_tracks(playlist, on_log) -> list[TrackInfo]
                               # default: Spotify playlist via `sp`. Other
                               # sources (YouTube Music) pass their own and
                               # sp=None.

    Caps: the caller (GUI) is expected to have already limited the selection to
    MAX_FOLDER_PLAYLISTS, but the 100-song per-folder cap is enforced here.

    Returns a SyncSummary; raises FfmpegMissingError if ffmpeg is absent
    (nothing can be produced without it).
    """
    on_track_progress = on_track_progress or _noop
    on_log = on_log or _noop
    is_cancelled = is_cancelled or (lambda: False)
    if fetch_tracks is None:
        def fetch_tracks(playlist, log):
            return spotify_client.get_playlist_tracks(sp, playlist.spotify_id, log)

    output_root = Path(output_root)
    output_root.mkdir(parents=True, exist_ok=True)

    if not youtube_download.ffmpeg_available():
        raise youtube_download.FfmpegMissingError(
            "ffmpeg was not found on your PATH. Install it and re-run — see "
            "the README's ffmpeg prerequisite section."
        )

    summary = SyncSummary()
    total = len(selected_playlists)
    for pos, playlist in enumerate(selected_playlists, start=1):
        if is_cancelled():
            summary.cancelled = True
            break
        result = _sync_one_playlist(
            fetch_tracks, playlist, pos, total, output_root,
            on_track_progress, on_log, is_cancelled,
        )
        summary.playlists.append(result)

    if is_cancelled():
        summary.cancelled = True

    return summary
