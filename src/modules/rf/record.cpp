#include "record.h"
#include "core/utils.h"
#include "core/wifi/telegram.h"
#include "protocols/rf_config.h"
#include "protocols/rf_decoder.h"
#include "rf_finder.h"
#include "rf_history.h"
#include "rf_utils.h"
#include <ELECHOUSE_CC1101_SRC_DRV.h>
float phase = 0.0;
float lastPhase = 2 * PI;
unsigned long lastAnimationUpdate = 0;
void sinewave_animation() {
    if (millis() - lastAnimationUpdate < 10) return;

    tft.drawPixel(0, 0, 0);

    int centerY = (tftHeight / 2) + 20;
    int amplitude = (tftHeight / 2) - 40;
    int sinewaveWidth = 5;

    for (int x = 20; x < tftWidth - 20; x++) {
        int lastY = centerY + amplitude * sin(lastPhase + x * 0.05);
        int y = centerY + amplitude * sin(phase + x * 0.05);
        tft.drawFastVLine(x, lastY, sinewaveWidth, bruceConfig.bgColor);
        tft.drawFastVLine(x, y, sinewaveWidth, bruceConfig.priColor);
    }

    lastPhase = phase;
    phase += 0.15;
    if (phase >= 2 * PI) { phase = 0.0; }
    lastAnimationUpdate = millis();
}

void rf_raw_record_draw(RawRecordingStatus status) {
    tft.setCursor(2 * BORDER_PAD_X, BORDER_PAD_Y + LH * FP + 2);
    tft.setTextSize(FP);
    if (status.frequency <= 0) {
        tft.setTextColor(bruceConfig.priColor, bruceConfig.bgColor);
        tft.print("Looking for frequency...");
        tft.setTextColor(getColorVariation(bruceConfig.priColor), bruceConfig.bgColor);
        tft.println("   Press [ESC] to exit  ");
        tft.setTextColor(bruceConfig.priColor, bruceConfig.bgColor);
        // The frequency scan function calls the animation
    } else if (!status.recordingStarted) {
        tft.setTextColor(bruceConfig.priColor, bruceConfig.bgColor);
        tft.print("Waiting for signal on " + String(status.frequency) + " MHz...");
        sinewave_animation();
    } else if (status.recordingFinished) {
        tft.setTextColor(bruceConfig.priColor, bruceConfig.bgColor);
        tft.print("Recording finished.");
        tft.setTextColor(getColorVariation(bruceConfig.priColor), bruceConfig.bgColor);
        tft.println("   Press [OK] to save   ");
        tft.setTextColor(bruceConfig.priColor, bruceConfig.bgColor);
    } else if (status.latestRssi < 0) {
        tft.setTextColor(bruceConfig.priColor, bruceConfig.bgColor);
        tft.print("Recording: ");
        tft.print(status.frequency);
        tft.print(" MHz");
        tft.setTextColor(getColorVariation(bruceConfig.priColor), bruceConfig.bgColor);
        tft.println("   Press [OK] to stop ");
        tft.setTextColor(bruceConfig.priColor, bruceConfig.bgColor);
        // Calculate bar dimensions
        int centerY = (TFT_WIDTH / 2) + 20;      // Center axis for the bars
        int maxBarHeight = (TFT_WIDTH / 2) - 50; // Maximum height of the bars

        // Draw the latest bar
        int rssi = status.latestRssi;
        // Normalize RSSI to bar height (RSSI values are typically negative)
        int barHeight = map(rssi, -90, -45, 1, maxBarHeight);

        // Calculate bar position
        int x = 20 + (int)(status.rssiCount * 1.35);
        int yTop = centerY - barHeight;

        // Draw the bar
        tft.drawFastVLine(x, yTop, barHeight * 2, bruceConfig.priColor);
    }
}

static size_t rf_durations_to_rmt_symbols(const std::vector<int> &durations, rmt_symbol_word_t **out) {
    *out = nullptr;
    if (durations.empty()) return 0;

    size_t symbolCount = (durations.size() + 1) / 2;
    rmt_symbol_word_t *code = (rmt_symbol_word_t *)malloc(symbolCount * sizeof(rmt_symbol_word_t));
    if (code == nullptr) return 0;

    for (size_t i = 0; i < symbolCount; i++) {
        rmt_symbol_word_t symbol = {};

        int d0 = durations[i * 2];
        symbol.level0 = d0 > 0 ? 1 : 0;
        symbol.duration0 = abs(d0);

        size_t j = i * 2 + 1;
        if (j < durations.size()) {
            int d1 = durations[j];
            symbol.level1 = d1 > 0 ? 1 : 0;
            symbol.duration1 = abs(d1);
        } else {
            symbol.level1 = symbol.level0 ? 0 : 1;
            symbol.duration1 = 0;
        }

        code[i] = symbol;
    }

    *out = code;
    return symbolCount;
}

static void rf_raw_record_start(RawRecordingStatus &status) {
    if (status.recordingStarted) return;
    status.firstSignalTime = millis();
    status.recordingStarted = true;
    tft.drawPixel(0, 0, 0);
    tft.fillRect(10, 30, tftWidth - 20, tftHeight - 40, bruceConfig.bgColor);
}

static void rf_raw_record_accept_capture(
    RawRecording &recorded, RawRecordingStatus &status, bool &fakeRssiPresent, rmt_symbol_word_t *code,
    size_t codeLength, unsigned long long signalDuration
) {
    fakeRssiPresent = true;

    unsigned long receivedTime = millis();
    recorded.codes.push_back(code);
    recorded.codeLengths.push_back(codeLength);

    if (status.lastSignalTime != 0) {
        unsigned long signalDurationMs = signalDuration / RMT_1MS_TICKS;
        uint16_t gap = (uint16_t)(receivedTime - status.lastSignalTime - signalDurationMs - 5);
        recorded.gaps.push_back(gap);
    }
    rf_raw_record_start(status);
    status.lastSignalTime = receivedTime;
}

static void rf_raw_record_poll(
    RfRxSession &rx, RawRecording &recorded, RawRecordingStatus &status, bool &fakeRssiPresent
) {
    std::vector<int> durations;
    if (!rx.poll(durations) || durations.size() < 5) return;

    rmt_symbol_word_t *code = nullptr;
    size_t codeLength = rf_durations_to_rmt_symbols(durations, &code);
    if (codeLength == 0) return;

    unsigned long long signalDuration = 0;
    for (int d : durations) signalDuration += abs(d);
    rf_raw_record_accept_capture(recorded, status, fakeRssiPresent, code, codeLength, signalDuration);
    RF_DBG("raw record: durations=%u symbols=%u", (unsigned)durations.size(), (unsigned)codeLength);
}

static void rf_raw_record_update_status(
    RawRecordingStatus &status, bool &fakeRssiPresent, bool rssiFeature
) {
    if (status.recordingStarted &&
        (status.lastRssiUpdate == 0 || millis() - status.lastRssiUpdate >= 100)) {
        if (fakeRssiPresent) status.latestRssi = -45;
        else status.latestRssi = -90;
        fakeRssiPresent = false;

        if (rssiFeature) status.latestRssi = ELECHOUSE_cc1101.getRssi();

        status.rssiCount++;
        status.lastRssiUpdate = millis();
    }
}

#define RECORD_THRESHOLD -74 // dBm, the weakest signal taken. A remote 1 m away can be as low as -72, the noise stays below -78
#define RECORD_ANIMATION_MS 200 // a full redraw takes longer than a hop

// Looks for a transmitter on the same frequencies as Scan/copy. Returns 0 when cancelled.
static float rf_freq_scan() {
    RfHunter hunter;
    RfReading found;
    unsigned long animatedAt = 0;
    while (!check(EscPress)) {
        previousMillis = millis();
        check(SelPress); // a pending press would cut the measure of the frequency short
        if (hunter.step(RECORD_THRESHOLD, found)) {
            Serial.println("Frequency Found: " + String(found.mhz));
            return found.mhz;
        }
        // Not while a signal is being checked: it may last only a moment.
        if (hunter.hits == 0 && millis() - animatedAt >= RECORD_ANIMATION_MS) {
            sinewave_animation();
            animatedAt = millis();
        }
    }
    return 0;
}

void rf_raw_record_create(RawRecording &recorded, bool &returnToMenu, float startFreq) {
    RawRecordingStatus status;

    bool fakeRssiPresent = false;
    bool rssiFeature = false;
    rssiFeature = bruceConfigPins.rfModule == CC1101_SPI_MODULE;

    tft.fillScreen(bruceConfig.bgColor);
    drawMainBorder();

    if (rssiFeature && startFreq <= 0) rf_range_selection(bruceConfigPins.rfFreq);
    if (homeRequested()) {
        returnToMenu = true;
        return;
    }

    tft.fillScreen(bruceConfig.bgColor);
    drawMainBorder();
    rf_raw_record_draw(status);

    const String range = rf_range_name(!rssiFeature || startFreq > 0 || bruceConfigPins.rfFxdFreq);
    status.frequency = startFreq > 0 ? startFreq : bruceConfigPins.rfFreq;
    if (rssiFeature && !bruceConfigPins.rfFxdFreq && startFreq <= 0) {
        rf_set_session_fixed(false); // hopping profile
        if (!initRfModule("rx", 433.92)) {
            returnToMenu = true;
            return;
        }
        status.frequency = rf_freq_scan();
        deinitRfModule();
        if (status.frequency <= 0) { // cancelled
            returnToMenu = true;
            return;
        }
    }

    // Record with the fixed-frequency profile, but do not save the frequency found as the fixed
    // one: the next recording would listen only there. Replay uses the same profile.
    rf_set_session_fixed(true);
    if (!initRfModule("rx", status.frequency)) {
        returnToMenu = true;
        return;
    }
    Serial.println("RF Module Initialized");
    recorded.frequency = status.frequency;

    // Erase sinewave animation
    tft.drawPixel(0, 0, 0);
    tft.fillRect(10, 30, tftWidth - 20, tftHeight - 40, bruceConfig.bgColor);
    rf_raw_record_draw(status);

    // Start recording. The same receiver as Scan/copy: it keeps the repeated frames in one capture.
    // Closing a capture at every pause lost the start of the following frame.
    delay(200);
    RfRxSession rx;
#if defined(BOARD_HAS_PSRAM) && !defined(LITE_VERSION)
    const bool receiving = rx.begin(true, 8192);
#else
    const bool receiving = rx.begin(true);
#endif
    if (!receiving) {
        deinitRfModule();
        returnToMenu = true;
        return;
    }
    Serial.println("RAW recorder initialized");
    int peakRssi = -128; // of the remote, for the message on the phone

    while (!status.recordingFinished) {
        previousMillis = millis();
        rf_raw_record_poll(rx, recorded, status, fakeRssiPresent);
        // The capture arrives when the remote is released: show at once that it is being recorded.
        if (rssiFeature && !status.recordingStarted && ELECHOUSE_cc1101.getRssi() >= RECORD_THRESHOLD)
            rf_raw_record_start(status);

        rf_raw_record_update_status(status, fakeRssiPresent, rssiFeature);
        if (rssiFeature) peakRssi = max(peakRssi, ELECHOUSE_cc1101.getRssi());

        // Stop recording after 20 seconds
        if (status.recordingStarted && millis() - status.firstSignalTime >= 20000)
            status.recordingFinished = true;
        if (check(SelPress) && status.recordingStarted) status.recordingFinished = true;
        if (check(EscPress)) {
            status.recordingFinished = true;
            returnToMenu = true;
        }
        rf_raw_record_draw(status);
        vTaskDelay(pdMS_TO_TICKS(10));
    }

    // With the remote still pressed the capture is not over yet: silence the radio to get it.
    if (rssiFeature && !returnToMenu) {
        ELECHOUSE_cc1101.setSidle();
        const unsigned long stoppedAt = millis();
        while (millis() - stoppedAt < 100) {
            rf_raw_record_poll(rx, recorded, status, fakeRssiPresent);
            vTaskDelay(pdMS_TO_TICKS(5));
        }
    }

    Serial.println("Recording stopped: " + String(recorded.codes.size()) + " captures");
    rx.end();
    deinitRfModule();
    if (!recorded.codes.empty())
        telegramNotify(
            "Record RAW: " + String(recorded.frequency, 2) + " MHz\nRange: " + range + "\n" +
            (rssiFeature ? telegramSignal(peakRssi) + "\n" : "") +
            String(recorded.codes.size()) + " captures, not saved yet\n" + rf_history_time()
        );
    if (recorded.codes.empty() && !returnToMenu) {
        displayError("Nothing recorded", true);
        returnToMenu = true;
    }
}

int rf_raw_record_options(bool saved) {
    int option = 0;
    options = {
        {"Replay", [&]() { option = 1; }},
        {"Save",   [&]() { option = 2; }},
        {"Exit",   [&]() { option = 4; }},
    };
    if (saved) {
        options.erase(options.begin() + 1);
        options.insert(options.begin() + 1, {"Record another", [&]() { option = 3; }});
    } else {
        options.insert(options.begin() + 1, {"Discard", [&]() { option = 3; }});
    }
    loopOptions(options);

    return option;
}

void rf_raw_record(float startFreq) {
    bool replaying = false;
    bool returnToMenu = false;
    bool saved = false;
    int option = 3;
    RawRecording recorded;
    while (option != 4) {
        if (option == 1) { // Replay
            rf_raw_emit(recorded, returnToMenu);
        } else if (option == 2) { // Save
            saved = true;
            rf_raw_save(recorded);
        } else if (option == 3) { // Discard
            saved = false;
            for (auto &code : recorded.codes) free(code);
            recorded.codes.clear();
            recorded.codeLengths.clear();
            recorded.gaps.clear();
            recorded.frequency = 0;
            rf_raw_record_create(recorded, returnToMenu, startFreq);
        }

        if (returnToMenu || check(EscPress)) break;
        option = rf_raw_record_options(saved);
        if (homeRequested()) break;
        vTaskDelay(pdMS_TO_TICKS(1));
    }
    for (auto &code : recorded.codes) free(code);
    recorded.codes.clear();
    recorded.codeLengths.clear();
    recorded.gaps.clear();
    recorded.frequency = 0;
    rf_set_session_fixed(false);
}
