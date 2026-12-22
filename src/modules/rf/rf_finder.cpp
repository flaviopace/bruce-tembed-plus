#include "rf_finder.h"
#include "core/display.h"
#include "core/mykeyboard.h"
#include "core/utils.h"
#include "rf_scan.h"
#include "rf_utils.h"
#include <globals.h>

#define FINDER_COARSE_BW 650.0f
#define FINDER_FINE_BW 58.0f
#define FINDER_FINE_SPAN 0.30f // MHz on each side of the coarse result
#define FINDER_FINE_STEP 0.02f
#define FINDER_HISTORY 5
#define FINDER_SAME_MHZ 0.05f // readings closer than this are the same transmitter
#define FINDER_RSSI_MIN -100
#define FINDER_RSSI_MAX -20

void rf_hop(float mhz, float bandwidth) {
    ELECHOUSE_cc1101.setSidle();
    if (bandwidth > 0) ELECHOUSE_cc1101.setRxBW(bandwidth);
    setMHZ(mhz);
    ELECHOUSE_cc1101.SetRx();
}

namespace {
struct Reading {
    float mhz = 0.f;
    int rssi = FINDER_RSSI_MIN;
};

struct Finder {
    int threshold = -65;
    Reading shown;
    bool live = false;
    float history[FINDER_HISTORY] = {0};
    bool full = true;

    static bool interrupted() { return EscPress || SelPress; }

    // OOK signals are off part of the time: keep the best of a few samples.
    static int level(int samples) {
        int best = -200;
        vTaskDelay(pdMS_TO_TICKS(2));
        for (int i = 0; i < samples; i++) {
            if (i) vTaskDelay(pdMS_TO_TICKS(1));
            best = max(best, ELECHOUSE_cc1101.getRssi());
        }
        return best;
    }

    static Reading coarse() {
        Reading best;
        for (int i = range_limits[3][0]; i <= range_limits[3][1] && !interrupted(); i++) {
            rf_hop(subghz_frequency_list[i], i == range_limits[3][0] ? FINDER_COARSE_BW : 0);
            int rssi = level(2);
            if (rssi > best.rssi) best = {subghz_frequency_list[i], rssi};
        }
        return best;
    }

    static Reading fine(float center) {
        Reading best;
        const int steps = lroundf(FINDER_FINE_SPAN / FINDER_FINE_STEP);
        for (int i = -steps; i <= steps && !interrupted(); i++) {
            float mhz = center + i * FINDER_FINE_STEP;
            rf_hop(mhz, i == -steps ? FINDER_FINE_BW : 0);
            int rssi = level(3);
            if (rssi > best.rssi) best = {mhz, rssi};
        }
        return best;
    }

    void remember(float mhz) {
        if (history[0] > 0 && fabsf(history[0] - mhz) < FINDER_SAME_MHZ) {
            history[0] = mhz;
            return;
        }
        for (int i = FINDER_HISTORY - 1; i > 0; i--) history[i] = history[i - 1];
        history[0] = mhz;
        Serial.println("Finder: " + String(mhz, 3) + " MHz");
    }

    void draw() {
        const int bigY = tftHeight / 2 - 38;
        const int barX = BORDER_PAD_X + 10;
        const int barW = tftWidth - 2 * barX;
        const int barY = bigY + 42;
        const int barH = 12;
        const uint16_t fg = bruceConfig.priColor;
        const uint16_t dim = getColorVariation(bruceConfig.priColor);
        const uint16_t bg = bruceConfig.bgColor;

        if (full) {
            drawMainBorderWithTitle("Frequency Finder");
            tft.drawRect(barX - 2, barY - 2, barW + 4, barH + 4, dim);
            tft.setTextSize(FP);
            tft.setTextColor(dim, bg);
            tft.drawCentreString("[SEL] Options", tftWidth / 2, tftHeight - BORDER_PAD_X - FP * LH, 1);
            full = false;
        }

        // Bright while the transmitter is on the air, dimmed when it is the last reading.
        tft.setTextSize(4);
        tft.setTextColor(live ? fg : dim, bg);
        tft.drawCentreString(shown.mhz > 0 ? String(shown.mhz, 2) : String("---.--"), tftWidth / 2, bigY, 1);

        int width = live ? map(constrain(shown.rssi, FINDER_RSSI_MIN, FINDER_RSSI_MAX), FINDER_RSSI_MIN,
                               FINDER_RSSI_MAX, 0, barW)
                         : 0;
        tft.fillRect(barX, barY, width, barH, fg);
        tft.fillRect(barX + width, barY, barW - width, barH, bg);
        int mark = map(threshold, FINDER_RSSI_MIN, FINDER_RSSI_MAX, 0, barW);
        tft.drawFastVLine(barX + mark, barY, barH, dim);

        String info = live              ? "Signal " + String(shown.rssi) + " dBm"
                      : shown.mhz > 0   ? String("Last signal heard")
                                        : String("Hold the remote close and keep it pressed");
        String past = "";
        for (int i = 0; i < FINDER_HISTORY && history[i] > 0; i++)
            past += (i ? "  " : "Last: ") + String(history[i], 2);
        drawCentred(info, barY + barH + 8);
        drawCentred(past, barY + barH + 22);
    }

    static void drawCentred(const String &text, int y) {
        tft.fillRect(BORDER_PAD_X, y, tftWidth - 2 * BORDER_PAD_X, FP * LH, bruceConfig.bgColor);
        tft.setTextSize(FP);
        tft.setTextColor(bruceConfig.priColor, bruceConfig.bgColor);
        tft.drawCentreString(text, tftWidth / 2, y, 1);
    }

    // Returns false when the finder has to close.
    bool menu() {
        bool capture = false;
        options = {};
        if (shown.mhz > 0) options.push_back({"Capture on " + String(shown.mhz, 2), [&]() { capture = true; }});
        options.push_back({"Threshold = " + String(threshold), [this]() {
                               threshold = threshold <= -85 ? -55 : threshold - 10;
                           }});
        options.push_back({"Clear", [this]() {
                               shown = Reading();
                               for (float &mhz : history) mhz = 0.f;
                           }});
        options.push_back({"Close Menu", []() {}});
        loopOptions(options, MENU_TYPE_REGULAR, "Finder", 0, false, false, 0, true, true);
        if (homeRequested()) return false;
        if (capture) RFScan scan(shown.mhz);
        full = true;
        return !homeRequested();
    }

    void run() {
        if (!initRfModule("rx", 433.92f)) return;
        draw();
        while (true) {
            if (check(EscPress)) break;
            if (check(SelPress)) {
                deinitRfModule();
                if (!menu() || !initRfModule("rx", 433.92f)) break;
                live = false;
                draw();
                continue;
            }
            // Follow the current transmitter, otherwise search every band.
            Reading found;
            if (live) found = fine(shown.mhz);
            else {
                found = coarse();
                if (found.rssi > threshold) found = fine(found.mhz);
            }
            if (interrupted()) continue;

            bool wasLive = live;
            live = found.rssi > threshold;
            if (live) {
                shown = found;
                remember(found.mhz);
            }
            if (live || wasLive) draw();
        }
        deinitRfModule();
    }
};
} // namespace

void rf_frequency_finder() {
    if (bruceConfigPins.rfModule != CC1101_SPI_MODULE) {
        displayError("only for CC1101 module", true);
        return;
    }
    Finder finder;
    finder.run();
}
