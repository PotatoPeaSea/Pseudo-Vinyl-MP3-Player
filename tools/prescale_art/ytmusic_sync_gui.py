#!/usr/bin/env python3
"""
YouTube Music Sync tab for the Pseudo Vinyl Converter.

Same flow and pipeline as the Spotify Sync tab, but playlists come from
pasted YouTube Music / YouTube playlist or album links (read by yt-dlp), so
no account link or API key is needed. Each track already names its exact
video, so the pipeline skips the YouTube search/match step.
"""

import threading
import tkinter as tk

from prescale_art_gui import C, FONT_FAMILY, FONT_MONO
from spotify_sync_gui import SpotifySyncTab
from spotify_sync import sync_pipeline, ytmusic_source
from spotify_sync.limits import MAX_FOLDER_PLAYLISTS

NO_COOKIES = "none (public / unlisted only)"


class YTMusicSyncTab(SpotifySyncTab):
    """Builds and drives the 'YouTube Music Sync' notebook tab."""

    TITLE = "YouTube Music Sync"
    SUBTITLE = ("Paste YouTube Music playlist or album links, load them, and "
                "press to assemble SD-ready folders.")
    PLACEHOLDER = "Paste playlist links above and press Load Playlists."
    EMPTY_TEXT = "None of the links could be loaded — see the log below."
    LOAD_LABEL = "Load Playlists"

    # ── Source hooks ─────────────────────────────────────────────────────

    def _build_source_controls(self, f):
        tk.Label(
            f, text="Playlist / album links (one per line):",
            font=(FONT_FAMILY, 10, "bold italic"),
            bg=C["bg"], fg=C["text_dim"], anchor="w",
        ).pack(fill="x")

        url_border = tk.Frame(f, bg=C["border"], bd=2, relief="sunken")
        url_border.pack(fill="x", pady=(2, 6))
        self.url_text = tk.Text(
            url_border, height=4, font=(FONT_MONO, 9), wrap="none",
            bg=C["surface"], fg=C["text"], insertbackground=C["accent"],
            bd=0, padx=8, pady=4,
        )
        self.url_text.pack(fill="x")

        row = tk.Frame(f, bg=C["bg"])
        row.pack(fill="x", pady=(0, 8))

        self.load_btn = tk.Button(
            row, text=self.LOAD_LABEL,
            font=(FONT_FAMILY, 10, "bold"),
            bg=C["accent"], fg=C["text_dark"],
            activebackground=C["accent_hover"], activeforeground=C["text_dark"],
            relief="ridge", cursor="hand2", padx=14, pady=4, bd=2,
            command=self._on_load_playlists,
        )
        self.load_btn.pack(side="left")

        tk.Label(
            row, text="Private playlists — sign-in cookies from:",
            font=(FONT_FAMILY, 9, "italic"),
            bg=C["bg"], fg=C["text_dim"],
        ).pack(side="left", padx=(14, 4))
        self.cookies_var = tk.StringVar(value=NO_COOKIES)
        self.cookies_menu = tk.OptionMenu(
            row, self.cookies_var, NO_COOKIES, *ytmusic_source.COOKIE_BROWSERS
        )
        self.cookies_menu.configure(
            font=(FONT_FAMILY, 9), bg=C["surface_hover"], fg=C["text"],
            activebackground=C["accent"], highlightthickness=0, bd=1,
        )
        self.cookies_menu.pack(side="left")

        self.load_status = tk.Label(
            f, text="", font=(FONT_FAMILY, 9, "italic"),
            bg=C["bg"], fg=C["text_dim"], anchor="w",
        )
        self.load_status.pack(fill="x", pady=(0, 4))

    def _init_source(self):
        pass  # nothing to link

    def _set_source_controls_enabled(self, enabled):
        state = "normal" if enabled else "disabled"
        self.load_btn.configure(state=state)
        self.cookies_menu.configure(state=state)

    def _run_sync(self, selected, output, **callbacks):
        # Tracks were already read at load time; no account client needed.
        return sync_pipeline.sync_playlists(
            None, selected, output,
            fetch_tracks=lambda playlist, log: playlist.tracks,
            **callbacks,
        )

    # ── Loading ──────────────────────────────────────────────────────────

    def _cookies_browser(self):
        value = self.cookies_var.get()
        return None if value == NO_COOKIES else value

    def _on_load_playlists(self):
        if self.is_busy:
            return
        urls = [u.strip() for u in self.url_text.get("1.0", "end").splitlines()
                if u.strip()]
        if not urls:
            self.load_status.configure(
                text="Paste at least one playlist link first.", fg=C["warning"]
            )
            return
        self.load_btn.configure(state="disabled", text="Loading…")
        self.load_status.configure(text="", fg=C["text_dim"])
        self._clear_log()
        threading.Thread(
            target=self._load_worker,
            args=(urls, self._cookies_browser()),
            daemon=True,
        ).start()

    def _load_worker(self, urls, cookies_browser):
        playlists = []
        for i, url in enumerate(urls, start=1):
            self.root.after(
                0, self.load_status.configure,
                {"text": f"Reading link {i}/{len(urls)}…", "fg": C["warning"]},
            )
            try:
                pl = ytmusic_source.load_playlist(url, cookies_browser)
            except Exception as e:
                self._log_ts(f"✗ Could not load {url}: {e}", "error")
                continue
            self._log_ts(f"✓ {pl.name} — {pl.track_count} tracks", "success")
            playlists.append(pl)
        self.root.after(0, self._populate_playlists, playlists)
        self.root.after(0, self._loaded, len(playlists), len(urls))

    def _loaded(self, ok, total):
        self.load_status.configure(
            text=f"Loaded {ok} of {total} link(s).",
            fg=C["success"] if ok == total else C["warning"],
        )
        # Pre-tick everything that was loaded, up to the device's folder cap.
        for i, (var, _p) in enumerate(self.row_vars):
            var.set(i < MAX_FOLDER_PLAYLISTS)
