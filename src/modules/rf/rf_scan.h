#ifndef __RF_SCAN_H__
#define __RF_SCAN_H__

#include "protocols/rf_decoder.h"
#include "rf_utils.h"
#include "structs.h"

#define _MAX_TRIES 3

// Bound both the entry count and retained payload bytes (200 kB total).
// Full PSRAM builds capture up to 8192 symbols; other boards retain 256.
#define _MAX_CAPTURED 10

// One entry of the Scan/Copy capture list: the decoded/raw signal plus the
// frequency it was heard on and whether it has already been written to storage.
struct RfCapture {
    RfCodes code;
    float freq = 0.f;
    bool saved = false;
};

class RFScan {
public:
    enum RFMenuOption {
        REPLAY,
        REPLAY_RAW,
        SAVE,
        SAVE_RAW,
        SIGNAL_INFO,
        DELETE_SIGNAL,
        SCAN_OPTIONS,
        RESET,
        RANGE,
        THRESHOLD,
        CLOSE_MENU,
        MAIN_MENU,
        NO_ACTION,
    };

    /////////////////////////////////////////////////////////////////////////////////////
    // Constructor
    /////////////////////////////////////////////////////////////////////////////////////
    // startFreq > 0: listen only there, without touching the saved range.
    explicit RFScan(float startFreq = 0.f);
    ~RFScan();

    /////////////////////////////////////////////////////////////////////////////////////
    // Life Cycle
    /////////////////////////////////////////////////////////////////////////////////////
    void setup();
    void loop();

private:
    RfRxSession _rx;
    RfCodes received;
    String title = "RF Scan Copy";
    bool restartScan = false;
    bool exitRequested = false;
    bool initFailed = false;
    uint64_t lastM5CaptureKey = 0;
    String lastM5CaptureProtocol = "";
    unsigned long lastM5CaptureMs = 0;
    bool ReadRAW = true;
    bool codesOnly = false;
    bool autoSave = false;
    // Range scan only: go back to hopping after a capture (or a timeout) instead of
    // turning the frequency that was found into the fixed one.
    bool autoResume = true;
    unsigned long lockedAtMs = 0;
    float pinnedFreq = 0.f;
    char hexString[64];
    float frequency = 0.f;
    uint8_t _try = 0;
    FreqFound _freqs[_MAX_TRIES]; // get the best RSSI out of _MAX_TRIES
    int idx = range_limits[bruceConfigPins.rfScanRange][0];
    float found_freq = 0.f;
    int rssi = -80;
    int rssiThreshold = -65;

    // Capture list shown on the scan screen: every signal kept in memory until
    // the user deletes it or leaves the feature.
    std::vector<RfCapture> captures;
    int selected = 0;
    int scrollOffset = 0;
    bool listDirty = true;
    int hopCount = 0; // hops since the last priority frequency
    int priorityIdx = 0;
    int gapHops = 0; // hops left between the predefined frequencies
    int gapBand = -1;
    float gapMhz = 0.f;
    float recheckFreq = 0.f; // where something was just heard
    int recheckLeft = 0;
    // Strongest signal heard recently by the range scan, shown on the status row.
    float peakFreq = 0.f;
    int peakRssi = 0;
    unsigned long peakMs = 0;
    unsigned long lastStatusMs = 0;
    String lastStatus = "";

    /////////////////////////////////////////////////////////////////////////////////////
    // State management
    /////////////////////////////////////////////////////////////////////////////////////
    bool handle_list_input();
    void open_signal_menu(int index);
    void open_scan_options();
    void set_option(RFMenuOption option, int index);

    /////////////////////////////////////////////////////////////////////////////////////
    // Operations
    /////////////////////////////////////////////////////////////////////////////////////
    bool decode_signal(const std::vector<int> &durations);
    bool read_raw(const std::vector<int> &durations);
    bool is_m5_duplicate_capture(const RfCodes &data);
    bool is_duplicate_capture(const RfCodes &data) const;
    bool add_capture();
    void delete_capture(int index);
    void replay_signal(int index, bool asRaw = false);
    void save_signal(int index, bool asRaw = false);
    void show_signal_info(int index);
    void draw_signal_card(int index);
    void reset_signals();
    void set_threshold();
    // void set_range(); // Using similar function from rf_utils.h

    /////////////////////////////////////////////////////////////////////////////////////
    // Utils
    /////////////////////////////////////////////////////////////////////////////////////
    void enable_receive();
    void init_freqs();
    bool fast_scan();
    float next_scan_frequency();
    float next_gap_frequency();
    void move_selection(int step);
    void draw_capture_list();
    String scan_status() const;
    void draw_status_line(const String &text, bool highlight);
    void update_scan_status(float mhz);
    String capture_label(int index) const;
};

void display_info(
    RfCodes received, int signals, bool ReadRAW = false, bool codesOnly = false, bool autoSave = false,
    const String &title = "", bool headless = false
);
void display_signal_data(RfCodes received, bool headless = false);

// name: file name without extension; empty = automatic (rcs / raw).
bool rfSaveSignal(
    float frequency, RfCodes codes, bool raw, char *key, bool autoSave = false, const String &name = ""
);
bool rf_is_rolling_code(const RfCodes &code);

String rf_scan(float start_freq, float stop_freq, int max_loops = -1);
// Keeps native ProtoPirate reception armed while the previous capture is decoded.
// Other callers retain the one-shot lifecycle by omitting this optional session.
class RfReceiveSession {
public:
    ~RfReceiveSession() { stop(); }
    void stop();
    RfReceiveSession() = default;
    RfReceiveSession(const RfReceiveSession &) = delete;
    RfReceiveSession &operator=(const RfReceiveSession &) = delete;
private:
    RfRxSession rx;
    bool radioActive = false;
    float frequency = 0;
    String preset, registers;
    friend String rfReceiveSignal(float, int, bool, bool, const String &, bool, RfReceiveSession *);
};

String rfReceiveSignal(
    float frequency = 0, int maxSeconds = -1, bool raw = false, bool headless = false,
    const String &rxPreset = "", bool interruptOnNavigation = false, RfReceiveSession *session = nullptr
);

// Shared native capture-list presentation and navigation reset.
void rf_clear_nav_state();
struct RfCaptureListState {
    bool valid = false;
    String title, status, footer;
    std::vector<String> labels;
    int selected = -1, scrollOffset = 0, width = 0, height = 0;
    size_t capacity = 0;
};

void rf_draw_capture_list(
    const String &title, const String &status, const String &footer,
    const std::vector<String> &labels, int selected, int &scrollOffset, size_t capacity,
    RfCaptureListState *previous = nullptr
);

#endif
