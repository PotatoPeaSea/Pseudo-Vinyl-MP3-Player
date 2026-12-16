#pragma once

/**
 * Rotary encoder (with push switch) + Next/Prev buttons — PCB v3.
 *
 * The board has no Play button, so the encoder push does two jobs, told
 * apart by how long it's held:
 *
 *   encoder turn        → ENC_CW / ENC_CCW, one per click
 *   encoder short push  → BTN_PLAY       (fires on release)
 *   encoder long push   → ENC_PRESS      (fires at LONG_PRESS_MS, still held)
 *   Next short press    → BTN_NEXT       (fires on release)
 *   Next long press     → BTN_NEXT_HOLD
 *   Prev press          → BTN_PREV       (fires on press)
 *
 * main.cpp maps these to player actions per screen. Events go into the
 * queue through Input::inject().
 */
namespace Controls {
    /// Set up the pins and the encoder interrupts
    void begin();

    /// Debounce the buttons and turn encoder clicks into events
    /// (call from the input task every INPUT_POLL_MS)
    void poll();
}
