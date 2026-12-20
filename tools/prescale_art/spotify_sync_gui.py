#!/usr/bin/env python3
"""
Spotify Sync tab for the Pseudo Vinyl Converter.

Reuses the vintage palette / fonts / threading+logging patterns from
prescale_art_gui.py for visual and behavioural consistency with the existing
Album Art tab. Owns its own link state, playlist list, progress bar and
activity log; drives the sync_pipeline on a background thread.
"""

import os
import sys
import threading
import subprocess
import tkinter as tk
from pathlib import Path

# Shared look-and-feel from the main GUI module.
from prescale_art_gui import C, FONT_FAMILY, FONT_MONO

from spotify_sync import spotify_auth, spotify_client
from spotify_sync import sync_pipeline
from spotify_sync.limits import (
    MAX_SONGS_PER_PLAYLIST,
    MAX_FOLDER_PLAYLISTS,
)
from spotify_sync.youtube_download import FfmpegMissingError


class SpotifySyncTab:
    """
    Builds and drives the 'Spotify Sync' notebook tab.

    Also the base for other playlist sources (see ytmusic_sync_gui.py): a
    subclass overrides the header text, _build_source_controls,
    _init_source, _set_source_controls_enabled, _load_worker and _run_sync.
    """

    TITLE = "Spotify Sync"
    SUBTITLE = "Link Spotify, pick playlists, and press to assemble SD-ready folders."
    PLACEHOLDER = "Link Spotify and load your playlists to choose what to sync."
    EMPTY_TEXT = "No playlists found on this account."
    LOAD_LABEL = "Load My Playlists"

    def __init__(self, parent, root):
        """
        parent : the ttk.Notebook (tab frames are created as its children)
        root   : the Tk root, used for thread-safe .after() marshaling
        """
        self.root = root
        self.frame = tk.Frame(parent, bg=C["bg"], padx=20, pady=14)

        # State
        self.sp = None
        self.playlists = []               # list[PlaylistSummary]
        self.row_vars = []                # list[(BooleanVar, PlaylistSummary)]
        self.output_path = tk.StringVar()
        self.is_busy = False
        self.cancel_requested = False

        # Live song status: written by the sync threads, drawn by _draw_songs.
        self._songs_lock = threading.Lock()
        self._active_songs = {}           # track index -> (title, phase, frac)
        self._songs_done = 0
        self._songs_pos = (1, 1, 0)       # playlist pos, playlists, tracks

        self._build_ui()
        self._init_source()

    # ── Source hooks (overridden by other sources) ───────────────────────

    def _init_source(self):
        self._refresh_link_state()

    def _set_source_controls_enabled(self, enabled):
        state = "normal" if enabled else "disabled"
        self.link_btn.configure(state=state)
        self.load_btn.configure(state=state)

    def _run_sync(self, selected, output, **callbacks):
        return sync_pipeline.sync_playlists(self.sp, selected, output, **callbacks)

    # ── UI construction ──────────────────────────────────────────────────

    def _build_ui(self):
        f = self.frame

        tk.Label(
            f, text=self.TITLE,
            font=(FONT_FAMILY, 15, "bold italic"),
            bg=C["bg"], fg=C["accent"],
        ).pack(anchor="w")
        tk.Label(
            f, text=self.SUBTITLE,
            font=(FONT_FAMILY, 9, "italic"),
            bg=C["bg"], fg=C["text_dim"],
        ).pack(anchor="w", pady=(0, 10))

        self._build_source_controls(f)
        self._build_common_ui(f)

    def _build_source_controls(self, f):
        # ── Link row ─────────────────────────────────────────────────────
        link_row = tk.Frame(f, bg=C["bg"])
        link_row.pack(fill="x", pady=(0, 8))

        self.link_btn = tk.Button(
            link_row, text="Link Spotify Account",
            font=(FONT_FAMILY, 10, "bold"),
            bg=C["accent"], fg=C["text_dark"],
            activebackground=C["accent_hover"], activeforeground=C["text_dark"],
            relief="ridge", cursor="hand2", padx=14, pady=6, bd=2,
            command=self._on_link_clicked,
        )
        self.link_btn.pack(side="left")

        self.link_status = tk.Label(
            link_row, text="Not linked",
            font=(FONT_FAMILY, 10, "italic"),
            bg=C["bg"], fg=C["text_dim"],
        )
        self.link_status.pack(side="left", padx=(12, 0))

        # ── Load playlists ───────────────────────────────────────────────
        self.load_btn = tk.Button(
            f, text="Load My Playlists",
            font=(FONT_FAMILY, 10),
            bg=C["surface_hover"], fg=C["text"],
            activebackground=C["accent"], activeforeground=C["text_dark"],
            relief="ridge", cursor="hand2", padx=10, pady=4, bd=2,
            command=self._on_load_playlists, state="disabled",
        )
        self.load_btn.pack(anchor="w", pady=(0, 8))

    def _build_common_ui(self, f):
        # ── Scrollable playlist checklist ────────────────────────────────
        list_border = tk.Frame(f, bg=C["border"], bd=2, relief="sunken")
        self.list_border = list_border
        list_border.pack(fill="both", expand=True)

        self.list_canvas = tk.Canvas(
            list_border, bg=C["surface"], highlightthickness=0, height=180
        )
        self.list_canvas.pack(side="left", fill="both", expand=True)
        list_scroll = tk.Scrollbar(
            list_border, command=self.list_canvas.yview,
            troughcolor=C["bg_mid"], bg=C["surface"],
        )
        list_scroll.pack(side="right", fill="y")
        self.list_canvas.configure(yscrollcommand=list_scroll.set)

        self.list_inner = tk.Frame(self.list_canvas, bg=C["surface"])
        self.list_canvas.create_window(
            (0, 0), window=self.list_inner, anchor="nw", tags="inner"
        )
        self.list_inner.bind(
            "<Configure>",
            lambda e: self.list_canvas.configure(
                scrollregion=self.list_canvas.bbox("all")
            ),
        )
        self.list_canvas.bind(
            "<Configure>",
            lambda e: self.list_canvas.itemconfigure("inner", width=e.width),
        )
        self._placeholder = tk.Label(
            self.list_inner,
            text=self.PLACEHOLDER,
            font=(FONT_FAMILY, 9, "italic"),
            bg=C["surface"], fg=C["text_dim"], pady=16,
        )
        self._placeholder.pack()

        # ── Over-cap banner ──────────────────────────────────────────────
        self.banner = tk.Label(
            f, text="", font=(FONT_FAMILY, 9, "bold"),
            bg=C["error"], fg=C["text"], anchor="w",
        )
        # packed/unpacked dynamically by _update_selection_state

        # ── Output row ───────────────────────────────────────────────────
        out_row = tk.Frame(f, bg=C["bg"])
        self.out_row = out_row
        out_row.pack(fill="x", pady=(8, 6))
        tk.Label(
            out_row, text="Output:", font=(FONT_FAMILY, 10, "bold italic"),
            bg=C["bg"], fg=C["text_dim"], width=7, anchor="w",
        ).pack(side="left")
        tk.Entry(
            out_row, textvariable=self.output_path, font=(FONT_MONO, 9),
            bg=C["surface"], fg=C["text"], insertbackground=C["accent"],
            relief="sunken", bd=2,
        ).pack(side="left", fill="x", expand=True, padx=(4, 4), ipady=3)
        tk.Button(
            out_row, text="Browse", font=(FONT_FAMILY, 9),
            bg=C["surface_hover"], fg=C["text"],
            activebackground=C["accent"], activeforeground=C["text_dark"],
            relief="ridge", cursor="hand2", padx=10, bd=2,
            command=self._browse_output,
        ).pack(side="left")

        # ── Start button ─────────────────────────────────────────────────
        self.start_btn = tk.Button(
            f, text="♫  Press to Cut the Record  ♫",
            font=(FONT_FAMILY, 13, "bold italic"),
            bg=C["accent"], fg=C["text_dark"],
            activebackground=C["accent_hover"], activeforeground=C["text_dark"],
            relief="ridge", cursor="hand2", padx=16, pady=10, bd=3,
            command=self._on_start, state="disabled",
        )
        self.start_btn.pack(fill="x", pady=(4, 8))

        # ── Progress ─────────────────────────────────────────────────────
        prog_outer = tk.Frame(f, bg=C["border"], padx=1, pady=1)
        prog_outer.pack(fill="x")
        self.progress_canvas = tk.Canvas(
            prog_outer, height=10, bg=C["progress_bg"], highlightthickness=0, bd=0
        )
        self.progress_canvas.pack(fill="x")
        self.progress_label = tk.Label(
            f, text="", font=(FONT_FAMILY, 9, "italic"),
            bg=C["bg"], fg=C["text_dim"], anchor="w",
        )
        self.progress_label.pack(fill="x", pady=(0, 6))

        # ── Songs in progress (takes the playlist list's place while syncing)
        self.songs_frame = tk.Frame(f, bg=C["surface"], padx=8, pady=4)
        self.song_rows = []
        for _ in range(sync_pipeline.PARALLEL_SONGS):
            row = tk.Frame(self.songs_frame, bg=C["surface"])
            row.pack(fill="x", pady=1)
            bar = tk.Canvas(
                row, width=110, height=8, bg=C["progress_bg"],
                highlightthickness=0, bd=0,
            )
            bar.pack(side="right")
            phase = tk.Label(
                row, font=(FONT_FAMILY, 9, "italic"), width=16, anchor="e",
                bg=C["surface"], fg=C["accent"],
            )
            phase.pack(side="right", padx=(6, 8))
            # width=1 so a long title is clipped instead of widening the row
            title = tk.Label(
                row, font=(FONT_FAMILY, 9), anchor="w", width=1,
                bg=C["surface"], fg=C["text"],
            )
            title.pack(side="left", fill="x", expand=True)
            self.song_rows.append((title, phase, bar))

        # ── Activity log ─────────────────────────────────────────────────
        log_border = tk.Frame(f, bg=C["border"], bd=2, relief="sunken")
        log_border.pack(fill="both", expand=True)
        self.log_text = tk.Text(
            log_border, bg=C["log_bg"], fg=C["text"],
            font=(FONT_MONO, 9), wrap="word", bd=0,
            padx=12, pady=8, state="disabled", cursor="arrow", height=8,
        )
        self.log_text.pack(fill="both", expand=True, side="left")
        log_scroll = tk.Scrollbar(
            log_border, command=self.log_text.yview,
            troughcolor=C["bg_mid"], bg=C["surface"],
        )
        log_scroll.pack(fill="y", side="right")
        self.log_text.configure(yscrollcommand=log_scroll.set)
        self.log_text.tag_configure("success", foreground=C["success"])
        self.log_text.tag_configure("warning", foreground=C["warning"])
        self.log_text.tag_configure("error", foreground=C["error"])
        self.log_text.tag_configure("info", foreground=C["accent"])
        self.log_text.tag_configure("dim", foreground=C["text_dim"])

    # ── Logging / progress (thread-safe) ─────────────────────────────────

    def _log(self, message, tag=None):
        self.log_text.configure(state="normal")
        self.log_text.insert("end", message + "\n", tag or ())
        self.log_text.see("end")
        self.log_text.configure(state="disabled")

    def _log_ts(self, message, tag=None):
        self.root.after(0, self._log, message, tag)

    def _clear_log(self):
        self.log_text.configure(state="normal")
        self.log_text.delete("1.0", "end")
        self.log_text.configure(state="disabled")

    def _set_progress(self, fraction, text=""):
        def _update():
            self.progress_canvas.delete("all")
            w = self.progress_canvas.winfo_width()
            fill_w = int(w * max(0.0, min(1.0, fraction)))
            if fill_w > 0:
                self.progress_canvas.create_rectangle(
                    0, 0, fill_w, 10, fill=C["progress_fill"], outline=""
                )
            self.progress_label.configure(text=text)
        self.root.after(0, _update)

    # How far through a song each phase starts, for the per-song bars.
    PHASE_START = {
        sync_pipeline.PHASE_SEARCH: 0.05,
        sync_pipeline.PHASE_PREPARE: 0.15,
        sync_pipeline.PHASE_DOWNLOAD: 0.5,
        sync_pipeline.PHASE_CONVERT: 0.65,
        sync_pipeline.PHASE_TAG: 0.9,
        sync_pipeline.PHASE_ART: 0.95,
    }

    def _on_track_progress(self, p_pos, p_total, t_idx, t_total,
                           title, phase, frac):
        """Called from the sync threads; only records state."""
        with self._songs_lock:
            if self._songs_pos != (p_pos, p_total, t_total):
                self._songs_pos = (p_pos, p_total, t_total)
                self._active_songs.clear()
                self._songs_done = 0
            if phase == sync_pipeline.PHASE_DONE:
                self._active_songs.pop(t_idx, None)
                self._songs_done += 1
            else:
                self._active_songs[t_idx] = (title, phase, frac)

    def _draw_songs(self):
        """Redraw song rows and overall bar; reschedules itself while busy."""
        if not self.is_busy:
            return
        with self._songs_lock:
            songs = sorted(self._active_songs.items())
            done = self._songs_done
            p_pos, p_total, t_total = self._songs_pos

        partial = 0.0
        for n, (title_lbl, phase_lbl, bar) in enumerate(self.song_rows):
            bar.delete("all")
            if n >= len(songs):
                title_lbl.configure(text="")
                phase_lbl.configure(text="")
                continue
            idx, (title, phase, frac) = songs[n]
            amount = self.PHASE_START.get(phase, 0.0)
            if phase == sync_pipeline.PHASE_DOWNLOAD and frac:
                amount += 0.15 * frac
                phase = f"{phase} {frac:.0%}"
            partial += amount
            title_lbl.configure(text=f"{idx}. {title}")
            phase_lbl.configure(text=phase)
            bar.create_rectangle(
                0, 0, int(110 * amount), 8, fill=C["progress_fill"], outline=""
            )

        if t_total:
            self._set_progress(
                (p_pos - 1 + (done + partial) / t_total) / p_total,
                f"Playlist {p_pos}/{p_total} · {done} of {t_total} songs finished",
            )
        self.root.after(150, self._draw_songs)

    # ── Link flow ────────────────────────────────────────────────────────

    def _refresh_link_state(self):
        if spotify_auth.is_linked():
            self.sp = spotify_auth.get_client()
            try:
                name = spotify_client.current_user_name(self.sp)
            except Exception:
                name = "Spotify"
            self.link_status.configure(
                text=f"Linked as {name}", fg=C["success"]
            )
            self.link_btn.configure(text="Re-link / Switch Account")
            self.load_btn.configure(state="normal")
        else:
            self.link_status.configure(text="Not linked", fg=C["text_dim"])
            self.load_btn.configure(state="disabled")

    def _on_link_clicked(self):
        if self.is_busy:
            return
        self.link_btn.configure(state="disabled")
        self.link_status.configure(text="Opening browser…", fg=C["warning"])
        threading.Thread(target=self._link_worker, daemon=True).start()

    def _link_worker(self):
        try:
            self.sp = spotify_auth.login(
                on_status=lambda m: self.root.after(
                    0, self.link_status.configure, {"text": m, "fg": C["warning"]}
                )
            )
        except Exception as e:
            self.root.after(0, self._link_failed, str(e))
            return
        self.root.after(0, self._link_succeeded)

    def _link_failed(self, msg):
        self.link_status.configure(text=f"Link failed: {msg}", fg=C["error"])
        self.link_btn.configure(state="normal")

    def _link_succeeded(self):
        self.link_btn.configure(state="normal")
        self._refresh_link_state()

    # ── Playlist loading ─────────────────────────────────────────────────

    def _on_load_playlists(self):
        if self.is_busy or not self.sp:
            return
        self.load_btn.configure(state="disabled", text="Loading…")
        threading.Thread(target=self._load_worker, daemon=True).start()

    def _load_worker(self):
        try:
            playlists = spotify_client.list_user_playlists(self.sp)
        except Exception as e:
            self.root.after(0, self._load_failed, str(e))
            return
        self.root.after(0, self._populate_playlists, playlists)

    def _load_failed(self, msg):
        self.load_btn.configure(state="normal", text="Load My Playlists")
        self.link_status.configure(text=f"Could not load playlists: {msg}",
                                   fg=C["error"])

    def _populate_playlists(self, playlists):
        self.playlists = playlists
        self.row_vars = []
        for w in self.list_inner.winfo_children():
            w.destroy()

        if not playlists:
            tk.Label(
                self.list_inner, text=self.EMPTY_TEXT,
                font=(FONT_FAMILY, 9, "italic"),
                bg=C["surface"], fg=C["text_dim"], pady=16,
            ).pack()
        for p in playlists:
            row = tk.Frame(self.list_inner, bg=C["surface"])
            row.pack(fill="x", padx=6, pady=1)

            var = tk.BooleanVar(value=False)
            var.trace_add("write", lambda *_: self._update_selection_state())
            self.row_vars.append((var, p))

            cb = tk.Checkbutton(
                row, variable=var, bg=C["surface"], activebackground=C["surface"],
                # Cream box + dark tick: the old near-black box hid the
                # (also dark) check mark, so checked/unchecked looked the same.
                selectcolor=C["text"], fg=C["text_dark"],
                activeforeground=C["text_dark"], highlightthickness=0, bd=0,
            )
            cb.pack(side="left")
            tk.Label(
                row, text=p.name, font=(FONT_FAMILY, 10),
                bg=C["surface"], fg=C["text"], anchor="w",
            ).pack(side="left")

            over = p.track_count > MAX_SONGS_PER_PLAYLIST
            count_text = f"{p.track_count} tracks"
            tk.Label(
                row, text=count_text, font=(FONT_FAMILY, 9, "italic"),
                bg=C["surface"], fg=C["text_dim"],
            ).pack(side="right")
            if over:
                tk.Label(
                    row,
                    text=f"⚠ only first {MAX_SONGS_PER_PLAYLIST} will sync",
                    font=(FONT_FAMILY, 8, "italic"),
                    bg=C["surface"], fg=C["warning"],
                ).pack(side="right", padx=(0, 10))

        self.load_btn.configure(state="normal", text=self.LOAD_LABEL)
        self._update_selection_state()

    # ── Selection / cap enforcement ──────────────────────────────────────

    def _selected(self):
        return [p for var, p in self.row_vars if var.get()]

    def _update_selection_state(self):
        selected = self._selected()
        n = len(selected)
        over_folder_cap = n > MAX_FOLDER_PLAYLISTS

        if over_folder_cap:
            self.banner.configure(
                text=f"  ⚠ {n} playlists selected — the device shows at most "
                     f"{MAX_FOLDER_PLAYLISTS} folders. Uncheck "
                     f"{n - MAX_FOLDER_PLAYLISTS} to continue."
            )
            if not self.banner.winfo_ismapped():
                self.banner.pack(fill="x", pady=(6, 0), before=self.out_row)
        else:
            if self.banner.winfo_ismapped():
                self.banner.pack_forget()

        can_start = (
            n > 0
            and not over_folder_cap
            and not self.is_busy
            and bool(self.output_path.get().strip())
        )
        self.start_btn.configure(state="normal" if can_start else "disabled")

    def _browse_output(self):
        from tkinter import filedialog
        path = filedialog.askdirectory(title="Select Output Folder")
        if path:
            self.output_path.set(path)
            self._update_selection_state()

    # ── Sync flow ────────────────────────────────────────────────────────

    def _on_start(self):
        if self.is_busy:
            # acts as cancel while running
            self.cancel_requested = True
            self._log_ts("■ Stopping after the songs in progress…", "warning")
            return

        selected = self._selected()
        output = self.output_path.get().strip()
        if not selected or not output:
            return

        self.is_busy = True
        self.cancel_requested = False
        self._clear_log()
        self._set_progress(0.0, "Starting…")
        with self._songs_lock:
            self._active_songs.clear()
            self._songs_done = 0
            self._songs_pos = (1, len(selected), 0)
        self.list_border.pack_forget()
        self.songs_frame.pack(fill="x", before=self.out_row)
        self._draw_songs()
        self.start_btn.configure(
            text="■  Stop the Press  ■", bg=C["error"], fg=C["text"]
        )
        self._set_source_controls_enabled(False)

        threading.Thread(
            target=self._sync_worker, args=(selected, output), daemon=True
        ).start()

    def _sync_worker(self, selected, output):
        try:
            summary = self._run_sync(
                selected, output,
                on_track_progress=self._on_track_progress,
                on_log=lambda m: self._log_ts(*self._tag_for(m)),
                is_cancelled=lambda: self.cancel_requested,
            )
        except FfmpegMissingError as e:
            self._log_ts(f"\n✗ {e}", "error")
            self.root.after(0, self._finish_sync, None)
            return
        except Exception as e:
            self._log_ts(f"\n✗ Sync failed: {e}", "error")
            self.root.after(0, self._finish_sync, None)
            return

        self.root.after(0, self._finish_sync, summary)

    @staticmethod
    def _tag_for(message):
        """Map a pipeline log line to a colour tag by its leading glyph."""
        if "✓" in message:
            return (message, "success")
        if "⚠" in message:
            return (message, "warning")
        if "✗" in message:
            return (message, "error")
        if message.startswith("▶"):
            return (message, "info")
        return (message, None)

    def _finish_sync(self, summary):
        self.is_busy = False
        self.songs_frame.pack_forget()
        self.list_border.pack(fill="both", expand=True, before=self.out_row)
        self.start_btn.configure(
            text="♫  Press to Cut the Record  ♫",
            bg=C["accent"], fg=C["text_dark"],
        )
        self._set_source_controls_enabled(True)

        if summary is not None:
            self._set_progress(1.0, "Done.")
            self._log("\n" + "─" * 44, "dim")
            for pr in summary.playlists:
                self._log(
                    f"  {pr.folder}/  —  {pr.synced} synced, "
                    f"{pr.skipped_no_match} no-match, "
                    f"{pr.skipped_error} failed, "
                    f"{pr.skipped_over_cap} over-cap",
                    "info",
                )
            if summary.cancelled:
                self._log("Sync cancelled.", "warning")
            else:
                self._log(f"Sync complete — {summary.total_synced} tracks ready.",
                          "success")
            out = self.output_path.get().strip()
            if out and os.path.isdir(out):
                self._log(f"♫ Output ready at: {out}", "info")
        self._update_selection_state()
