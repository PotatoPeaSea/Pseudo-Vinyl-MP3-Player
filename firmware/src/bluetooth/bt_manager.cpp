#include "bt_manager.h"
#include "../config.h"
#include <BluetoothA2DPSource.h>
#include <Preferences.h>
#include <esp_bt.h>   // esp_bt_sleep_disable
#include <esp_bt_main.h>
#include <freertos/FreeRTOS.h>
#include <freertos/ringbuf.h>

// ── Static state ────────────────────────────────────────────

// Adds a direct call to a known speaker. Discovery only sees speakers in
// pairing mode, so a paired speaker that is merely switched on is never found.
class DirectA2DPSource : public BluetoothA2DPSource {
public:
    // The library's own retry pages every 10s and never scans; BtMgr::maintain()
    // does the retrying instead, with scans in between.
    void disableLibraryRetry() { is_target_status_active = false; }

    // Returns false if the call could not be placed yet; try again shortly.
    bool callDevice(const uint8_t *addr) {
        if (s_a2d_state != APP_AV_STATE_DISCOVERING &&
            s_a2d_state != APP_AV_STATE_UNCONNECTED) return false;   // busy
        // Only ever call by ending a running scan. Connecting directly would
        // leave the library in UNCONNECTED, where it ignores the "connected"
        // event and never starts the audio stream.
        if (!discovery_active) {
            esp_bt_gap_start_discovery(ESP_BT_INQ_MODE_GENERAL_INQUIRY, 10, 0);
            return false;
        }
        memcpy(peer_bd_addr, addr, ESP_BD_ADDR_LEN);
        memcpy(last_connection, addr, ESP_BD_ADDR_LEN);   // disconnect() uses it
        // Same path as a scan hit: the library connects to peer_bd_addr
        // once the scan has stopped
        s_a2d_state = APP_AV_STATE_DISCOVERED;
        esp_bt_gap_cancel_discovery();
        return true;
    }
};
static DirectA2DPSource a2dp;

// By default the library scales the PCM by the volume the speaker reports,
// although the speaker already applies that volume itself: a low speaker
// volume was applied twice and came out near silent. Log it, don't apply it.
class ReportedVolume : public A2DPVolumeControl {
public:
    void update_audio_data(uint8_t *, uint16_t) override {}
    void update_audio_data(Frame *, uint16_t) override {}
    void set_volume(uint8_t v) override {
        Serial.printf("[BT] speaker volume: %d%%\n", v * 100 / 127);
    }
};
static ReportedVolume reportedVolume;

// Address of the saved speaker, learned from a scan hit, kept in NVS
static uint8_t targetAddr[ESP_BD_ADDR_LEN] = {0};
static volatile bool haveAddr = false;
static volatile bool saveAddr = false;      // write to NVS from maintain()
static volatile uint32_t nextCallMs = 0;
#define BT_FIRST_CALL_MS   2000     // after start or a dropout
#define BT_CALL_RETRY_MS   15000    // a failed call takes ~5s; scans run between
#define BT_CALL_BUSY_MS    500      // call not placed: scan not running yet, or busy
static RingbufHandle_t audioRb = nullptr;
static Preferences prefs;

static String targetName;
static volatile bool started = false;
static volatile bool connected = false;
static volatile bool closing = false;     // shutdown() is running: no new scans
static volatile bool streaming = false;   // A2DP media stream running
static String connectedDev;

static std::vector<BtDevice> found;
static portMUX_TYPE foundMux = portMUX_INITIALIZER_UNLOCKED;
static volatile bool listDirty = false;

// ── A2DP callbacks (run on BT stack task) ───────────────────

// Stutter diagnosis counters, logged rate-limited from the callbacks.
// Underruns = consumer outran the producer (zero-fill went to the speaker).
// Send timeouts = producer outran the consumer for >500ms (PCM was dropped).
// Underruns while playing → jitter or a decode rate below 44.1k stereo;
// see docs/MEMORY.md.
static volatile uint32_t underrunBytes = 0;
static volatile uint32_t sendTimeouts = 0;
static volatile uint32_t lastProducerWrite = 0;   // millis() of last writeAudio

// Stall watchdog: Bluedroid's A2DP source stops requesting data on L2CAP
// congestion; sometimes the un-congest event never arrives and the stream
// is dead until reboot ("media state STARTED" but zero pulls — seen on
// hardware with a pure tone, no SD/decode in the path). After ~4s of
// continuous send timeouts we force a disconnect; discovery then finds the
// target again and the connect path rebuilds the media stream fresh.
static volatile uint16_t consecTimeouts = 0;

// Feed PCM to the BT stack; zero-fill on underrun so the stream never stalls
static int32_t dataCallback(uint8_t *data, int32_t len) {
    // The stack can fire one last request with a NULL buffer during
    // disconnect teardown — writing into it crashed (StoreProhibited @0)
    // when the stall watchdog forced a disconnect
    if (!data || len <= 0) return 0;

    size_t got = 0;
    while (got < (size_t)len) {
        size_t itemSize = 0;
        uint8_t *item = (uint8_t *)xRingbufferReceiveUpTo(audioRb, &itemSize, 0, len - got);
        if (!item) break;
        memcpy(data + got, item, itemSize);
        vRingbufferReturnItem(audioRb, item);
        got += itemSize;
    }
    if (got < (size_t)len) {
        memset(data + got, 0, len - got);

        // Only count as an underrun if the producer wrote recently —
        // draining silence while nothing is playing is expected, not a fault
        uint32_t now = millis();
        if (now - lastProducerWrite < 1000) {
            underrunBytes += len - got;
            static uint32_t lastLog = 0;
            if (now - lastLog > 2000) {
                lastLog = now;
                // 176400 bytes/s at 44.1k stereo → /176 ≈ ms of silence inserted
                Serial.printf("[BT] underrun: %u bytes (~%u ms) zero-filled in last 2s\n",
                              underrunBytes, underrunBytes / 176);
                underrunBytes = 0;
            }
        }
    }
    return len;
}

// Called for every discovered device; return true to connect to it
static bool ssidCallback(const char *ssid, esp_bd_addr_t address, int rssi) {
    portENTER_CRITICAL(&foundMux);
    bool known = false;
    for (auto &d : found) {
        if (d.name == ssid) { d.rssi = rssi; known = true; break; }
    }
    if (!known && found.size() < MAX_BT_DEVICES) {
        found.push_back({String(ssid), rssi});
        listDirty = true;
    }
    portEXIT_CRITICAL(&foundMux);
    if (!known) Serial.printf("[BT] Found: %s (%d dBm)\n", ssid, rssi);

    bool match = targetName.length() > 0 && targetName == ssid;
    if (match && (!haveAddr || memcmp(targetAddr, address, ESP_BD_ADDR_LEN) != 0)) {
        memcpy(targetAddr, address, ESP_BD_ADDR_LEN);
        haveAddr = true;
        saveAddr = true;
    }
    return match;
}

static void connectionStateChanged(esp_a2d_connection_state_t state, void *) {
    // After a dropout, give the library time to settle before calling back.
    // Set before `connected` changes, because maintain() polls both from the
    // UI task and would otherwise call while the library is still tearing down.
    static bool linkUp = false;
    if (state == ESP_A2D_CONNECTION_STATE_CONNECTED) {
        linkUp = true;
    } else if (linkUp) {
        nextCallMs = millis() + BT_FIRST_CALL_MS;
        if (state == ESP_A2D_CONNECTION_STATE_DISCONNECTED) linkUp = false;
    }
    connected = (state == ESP_A2D_CONNECTION_STATE_CONNECTED);
    Serial.printf("[BT] state=%d free=%u largest=%u\n", (int)state,
                  ESP.getFreeHeap(), ESP.getMaxAllocHeap());
    switch (state) {
        case ESP_A2D_CONNECTION_STATE_CONNECTED:
            connectedDev = targetName;
            Serial.printf("[BT] Connected to %s\n", connectedDev.c_str());
            // Media start is left to the library's 10s heartbeat — do NOT
            // kick esp_a2d_media_ctrl(CHECK_SRC_RDY) from here. This
            // callback runs before the library's state machine reaches
            // CONNECTED, and the connecting-state handler re-issues a
            // CHECK on any media ACK: the two overlapping CHECK→START
            // sequences intermittently left btc_a2dp_source "started"
            // with a dead data path (3 of 4 kicked boots on hardware).
            // The heap-safety reason for the kick is gone anyway: the SD
            // mount now runs once in setup(), well before any connection —
            // by the time a connect happens FATFS has already settled, so
            // the heartbeat-driven start races nothing (no concurrent mount
            // to starve it, unlike the old connect-gated mount).
            break;
        case ESP_A2D_CONNECTION_STATE_CONNECTING:
            Serial.println("[BT] Connecting...");
            break;
        case ESP_A2D_CONNECTION_STATE_DISCONNECTING:
            Serial.println("[BT] Disconnecting...");
            break;
        default:
            streaming = false;   // no media stream without a connection
            Serial.println("[BT] Disconnected");
            // The library does NOT rescan after a disconnect or a failed
            // call, so restart discovery ourselves. maintain() also calls the
            // saved speaker directly.
            if (!closing) esp_bt_gap_start_discovery(ESP_BT_INQ_MODE_GENERAL_INQUIRY, 10, 0);
            break;
    }
}

// The stack only pulls from the ring buffer while audio state is STARTED
// (2). If this never logs 2 after a connect, the media-start handshake
// failed — playback will be silent with the ring buffer stuck full.
static void audioStateChanged(esp_a2d_audio_state_t state, void *) {
    streaming = (state == ESP_A2D_AUDIO_STATE_STARTED);
    Serial.printf("[BT] audio state=%d%s free=%u largest=%u\n", (int)state,
                  streaming ? " (streaming)" : "",
                  ESP.getFreeHeap(), ESP.getMaxAllocHeap());
}

// ── Public API ──────────────────────────────────────────────

void BtMgr::init() {
    prefs.begin("btcfg", false);
    targetName = prefs.getString("target", "");
    if (targetName.length()) {
        haveAddr = prefs.getBytesLength("addr") == ESP_BD_ADDR_LEN &&
                   prefs.getBytes("addr", targetAddr, ESP_BD_ADDR_LEN) == ESP_BD_ADDR_LEN;
        Serial.printf("[BT] Saved target: %s%s\n", targetName.c_str(),
                      haveAddr ? " (address known)" : "");
    }
}

void BtMgr::start() {
    if (started) return;

    if (!audioRb) {
        audioRb = xRingbufferCreate(BT_RINGBUF_BYTES, RINGBUF_TYPE_BYTEBUF);
    }

    portENTER_CRITICAL(&foundMux);
    found.clear();
    listDirty = true;
    portEXIT_CRITICAL(&foundMux);

    a2dp.set_local_name(BT_DEVICE_NAME);
    a2dp.set_ssid_callback(ssidCallback);
    a2dp.set_data_callback(dataCallback);
    a2dp.set_on_connection_state_changed(connectionStateChanged);
    a2dp.set_on_audio_state_changed(audioStateChanged);
    // Auto-reconnect OFF: with a saved address the library hammers a direct
    // connect (retries x1000) and never runs an inquiry scan, so no devices
    // ever appear in the UI list. We instead rely on continuous discovery +
    // the ssid_callback to auto-connect when the target is seen, which keeps
    // the scan list populated.
    a2dp.set_volume_control(&reportedVolume);
    a2dp.set_auto_reconnect(false);
    a2dp.disableLibraryRetry();
    // Secure Simple Pairing ("Just Works") — required by modern BT speakers
    // (JBL, etc.). Without it the ESP32 falls back to legacy PIN pairing.
    a2dp.set_ssp_enabled(true);
    a2dp.start();

    // Disable BT modem sleep (sniff-mode power save). With it on, the radio
    // periodically idles and source-mode A2DP audio chops at the speaker
    // even though the PCM pipeline is healthy — hardware showed stutter
    // with ZERO ring-buffer underruns/timeouts, i.e. the loss was after
    // the data callback, on the radio link.
    esp_err_t slp = esp_bt_sleep_disable();
    Serial.printf("[BT] modem sleep disabled: %s\n", esp_err_to_name(slp));

    // Max BR/EDR TX power (+9dBm; default is several dB lower). A marginal
    // link drops A2DP media packets after our callback with no error we can
    // see — raising TX power is the only link-robustness knob available.
    // Must be called after the controller is enabled (a2dp.start()).
    esp_err_t txp = esp_bredr_tx_power_set(ESP_PWR_LVL_P9, ESP_PWR_LVL_P9);
    Serial.printf("[BT] TX power max: %s\n", esp_err_to_name(txp));

    nextCallMs = millis() + BT_FIRST_CALL_MS;
    started = true;
    Serial.println("[BT] A2DP source started, discovering...");
}

void BtMgr::maintain() {
    if (!started) return;
    if (saveAddr) {
        saveAddr = false;
        prefs.putBytes("addr", targetAddr, ESP_BD_ADDR_LEN);
    }
    if (connected || !haveAddr) return;
    uint32_t now = millis();
    if ((int32_t)(now - nextCallMs) < 0) return;
    if (a2dp.callDevice(targetAddr)) {
        nextCallMs = now + BT_CALL_RETRY_MS;
        Serial.printf("[BT] Calling saved speaker: %s\n", targetName.c_str());
    } else {
        nextCallMs = now + BT_CALL_BUSY_MS;
    }
}

void BtMgr::stop() {
    if (!started) return;
    a2dp.end(false);   // keep BT controller memory so we can restart
    started = false;
    connected = false;
    streaming = false;
    Serial.println("[BT] A2DP source stopped");
}

void BtMgr::shutdown() {
    if (!started) return;
    closing = true;
    if (saveAddr) {
        saveAddr = false;
        prefs.putBytes("addr", targetAddr, ESP_BD_ADDR_LEN);
    }
    // Say goodbye properly, or the speaker waits for its own link timeout and
    // may refuse the reconnect after a quick wake-up
    if (connected) {
        a2dp.disconnect();
        for (int i = 0; i < 100 && connected; i++) delay(20);
    }
    started = false;
    esp_bt_gap_cancel_discovery();
    delay(50);
    // Not a2dp.end(): that forgets the speaker's address before disconnecting
    // and frees memory nobody needs any more. The radio must be off before
    // deep sleep, which is these two.
    esp_bluedroid_disable();
    esp_bt_controller_disable();
    Serial.println("[BT] Radio off");
}

bool BtMgr::isStarted() {
    return started;
}

bool BtMgr::isConnected() {
    return connected;
}

bool BtMgr::isStreaming() {
    return streaming;
}

String BtMgr::connectedName() {
    return connected ? connectedDev : String("");
}

void BtMgr::setTarget(const String &name) {
    if (name == targetName) return;   // no change — avoid redundant NVS writes
    targetName = name;
    prefs.putString("target", name);
    haveAddr = false;             // the old speaker's address; relearned on a scan hit
    saveAddr = false;
    prefs.remove("addr");
    Serial.printf("[BT] Target set: %s\n", name.c_str());
    // If already connected to something else, drop it so discovery
    // can pick up the new target
    if (connected && connectedDev != name) {
        a2dp.disconnect();
    }
}

String BtMgr::getTarget() {
    return targetName;
}

std::vector<BtDevice> BtMgr::scanResults() {
    portENTER_CRITICAL(&foundMux);
    std::vector<BtDevice> copy = found;
    portEXIT_CRITICAL(&foundMux);
    return copy;
}

bool BtMgr::scanListChanged() {
    if (!listDirty) return false;
    listDirty = false;
    return true;
}

void BtMgr::restartLink() {
    if (!connected) return;
    Serial.println("[BT] Connected but not streaming — forcing reconnect");
    a2dp.disconnect();
}

size_t BtMgr::writeAudio(const uint8_t *data, size_t len) {
    if (!started || !connected || !audioRb) {
        return len;   // drop silently; caller gates on isConnected()
    }
    lastProducerWrite = millis();
    if (xRingbufferSend(audioRb, data, len, pdMS_TO_TICKS(500)) == pdTRUE) {
        consecTimeouts = 0;
        return len;
    }
    // Full buffer for 500ms straight = consumer stalled; this PCM is lost
    sendTimeouts++;
    static uint32_t lastLog = 0;
    uint32_t now = millis();
    if (now - lastLog > 2000) {
        lastLog = now;
        Serial.printf("[BT] ringbuf send timeout x%u (consumer stalled, PCM dropped)\n",
                      sendTimeouts);
        sendTimeouts = 0;
    }
    // ~4s of continuous stall → the congestion never cleared; reconnect
    // (see the stall-watchdog note at the top of this file)
    if (++consecTimeouts >= 8 && connected) {
        consecTimeouts = 0;
        Serial.println("[BT] Media stream stalled >4s — forcing reconnect");
        a2dp.disconnect();
    }
    return 0;
}
