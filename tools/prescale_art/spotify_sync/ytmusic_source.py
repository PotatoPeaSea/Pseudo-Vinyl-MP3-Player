"""
YouTube Music as a playlist source (no Spotify needed).

The user pastes YouTube Music / YouTube playlist or album URLs. yt-dlp reads
the playlist directly (flat, metadata only), so every track already points at
an exact video — no search or fuzzy matching step. Full per-track metadata
(track / artist / album / cover thumbnail) is filled in at download time by
the pipeline from yt-dlp's info dict.

No account or API key is required for public and unlisted playlists. Private
playlists (and "Liked Music") need the user's YouTube login cookies, which
yt-dlp can read from an installed browser (cookies_browser="firefox", ...).
"""

import re
from dataclasses import dataclass, field
from typing import List, Optional

try:
    import yt_dlp
except ImportError as e:  # pragma: no cover - import guard
    raise ImportError(
        "'yt-dlp' is required for YouTube Music sync. Install with: pip install yt-dlp"
    ) from e

from .spotify_client import TrackInfo


# Browsers yt-dlp can pull cookies from. Chromium browsers on Windows often
# fail while the browser is open (cookie DB lock / app-bound encryption);
# Firefox is the most reliable choice.
COOKIE_BROWSERS = ("firefox", "chrome", "edge", "brave", "opera", "vivaldi")

# " - Topic" auto-generated artist channels ("Daft Punk - Topic").
_TOPIC_SUFFIX = re.compile(r"\s*-\s*Topic\s*$", re.IGNORECASE)


class PlaylistLoadError(RuntimeError):
    """The URL could not be read as a playlist."""


@dataclass
class YTPlaylist:
    url: str
    name: str
    owner: str
    tracks: List[TrackInfo] = field(default_factory=list)

    @property
    def track_count(self) -> int:
        return len(self.tracks)


def _base_opts(cookies_browser: Optional[str]) -> dict:
    opts = {"quiet": True, "no_warnings": True}
    if cookies_browser:
        opts["cookiesfrombrowser"] = (cookies_browser,)
    return opts


def clean_artist(name: Optional[str]) -> str:
    return _TOPIC_SUFFIX.sub("", name or "").strip()


def _clean_playlist_title(title: str) -> str:
    # yt-dlp names album playlists "Album - <name>".
    return re.sub(r"^Album\s*-\s*", "", title or "").strip()


def load_playlist(url: str, cookies_browser: Optional[str] = None) -> YTPlaylist:
    """
    Read a playlist/album URL into a YTPlaylist (in playlist order).
    Raises PlaylistLoadError if it can't be read or isn't a playlist.
    """
    url = url.strip()
    opts = _base_opts(cookies_browser)
    opts["extract_flat"] = "in_playlist"
    try:
        with yt_dlp.YoutubeDL(opts) as ydl:
            info = ydl.extract_info(url, download=False)
    except yt_dlp.utils.DownloadError as e:
        raise PlaylistLoadError(str(e)) from e

    if not info or info.get("_type") != "playlist":
        raise PlaylistLoadError(
            "That link is a single video, not a playlist or album."
        )

    tracks: List[TrackInfo] = []
    for entry in info.get("entries") or []:
        if not entry or not entry.get("id"):
            continue
        title = entry.get("title") or ""
        # Deleted/private videos show up as placeholder rows.
        if title in ("[Deleted video]", "[Private video]"):
            continue
        tracks.append(
            TrackInfo(
                title=title,
                artist=clean_artist(entry.get("channel") or entry.get("uploader")),
                album="",
                duration_ms=int((entry.get("duration") or 0) * 1000),
                art_url=None,  # filled from the full info dict at download
                spotify_id="",
                source_url=f"https://music.youtube.com/watch?v={entry['id']}",
            )
        )

    return YTPlaylist(
        url=url,
        name=_clean_playlist_title(info.get("title") or "") or "YouTube playlist",
        owner=clean_artist(info.get("uploader") or info.get("channel")),
        tracks=tracks,
    )
