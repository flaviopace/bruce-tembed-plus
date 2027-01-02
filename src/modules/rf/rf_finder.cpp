#include "rf_finder.h"
#include "core/display.h"
#include "core/mykeyboard.h"
#include "core/utils.h"
#include "rf_alert.h"
#include "record.h"
#include "rf_history.h"
#include "rf_quick.h"
#include "rf_scan.h"
#include "rf_utils.h"
#include <globals.h>

#define FINDER_FINE_BW 58.0f
#define FINDER_FINE_SPAN 0.30f // MHz on each side of the coarse result
#define FINDER_FINE_STEP 0.02f
#define FINDER_WIDE_STEP 0.60f // MHz, slightly less than the RF_HUNT_BW filter
#define FINDER_WIDE_TAIL 12 // steps still checked after a hit: a strong signal is heard early
#define NEAR_STEPS 5 // of FINDER_WIDE_STEP on each side
#define NEAR_PASSES 5
#define NEAR_LOSS 4 // dB a carrier may lose in the narrow filter; wideband splatter loses about 10
#define FINDER_NEAR_PASSES 5 // visits to the steps around a hit: the strongest one may have been in a pause
#define FINDER_AGAIN 5        // dB below the threshold where the same signal is recognised
#define FINDER_EXACT_LOSS 10  // dB the exact measure may lose; more: the press was already over
#define FINDER_STALE_READS 12 // visits to a step that the exact measure did not hear, about 5 ms
#define FINDER_THRESHOLD -70  // dBm, for Fast and Low. The noise of the quick hops stays below -75
#define FINDER_SHOW_MS 500    // between two updates of the noise on the screen
#define FINDER_HISTORY 5
#define FINDER_SAME_MHZ 0.05f // readings closer than this are the same transmitter
#define HARMONIC_FROM_MHZ 779.f // below this a harmonic would come from under 280 MHz
#define HARMONIC_CHECKS 3 // for each transmitter: the pause between two frames can hide the real one
#define HARMONIC_MARGIN 8 // dB below the threshold where the real one is still believed
#define HARMONIC_LOSS 15 // dB the real one may be weaker: the antenna can hear the harmonic better
#define HARMONIC_TOLERANCE 0.2f // MHz, between the measured frequency and a half or a third of the reading
#define FIXED_AFTER_MS 8000 // on the air for this long: not a remote
#define FIXED_PAUSE_MS 2000 // longer than a sweep of all the bands: the same transmitter was just lost for a moment
#define FIXED_SPAN 1.0f     // MHz on each side where the wide filter still hears it
#define FIXED_JUMP 3.0f     // MHz between two readings of a wide transmitter
#define FIXED_WIDTH_MAX 35.f // MHz, the readings on a wide transmitter move this much
#define FIXED_SILENT_SWEEPS 3
#define FIXED_SILENT_MS 3000 // and at least this long: a sweep can be very short
#define FIXED_MAX 8
#define FINDER_TOO_CLOSE -35 // dBm, the receiver starts to overload
#define HUNT_PRIORITY_EVERY 24 // hops between two visits to the priority frequencies, about 0.2 s
#define HUNT_STEP 0.60f // MHz, slightly less than the RF_HUNT_BW filter
#define HUNT_SURVEY_STEP 1.2f // MHz, about 0.3 s for a whole band
#define HUNT_BASE_LOSS 10 // dB
#define HUNT_RECHECKS 10 // about 55 ms, longer than the pause between two frames
#define FINDER_RSSI_MIN -100
#define FINDER_RSSI_MAX -20
// The antennas of the emergency services (TETRA, 390-395 MHz in Europe) are always on the air: they would
// hold the search there. It starts above 390.00, which some American remotes use.
#define ANTENNAS_FROM_MHZ 390.4f
#define ANTENNAS_TO_MHZ 395.f

static bool is_antenna_band(float mhz) { return mhz > ANTENNAS_FROM_MHZ && mhz < ANTENNAS_TO_MHZ; }

void rf_hop(float mhz, float bandwidth) {
    ELECHOUSE_cc1101.setSidle();
    if (bandwidth > 0) ELECHOUSE_cc1101.setRxBW(bandwidth);
    setMHZ(mhz);
    ELECHOUSE_cc1101.SetRx();
}

int rf_level(int samples) {
    int best = -200;
    vTaskDelay(pdMS_TO_TICKS(2));
    for (int i = 0; i < samples; i++) {
        if (i) vTaskDelay(pdMS_TO_TICKS(1));
        best = max(best, ELECHOUSE_cc1101.getRssi());
    }
    return best;
}

RfReading rf_measure_fine(float center) {
    RfReading best;
    const int steps = lroundf(FINDER_FINE_SPAN / FINDER_FINE_STEP);
    bool narrow = false;
    for (int i = -steps; i <= steps && !EscPress && !SelPress; i++) {
        float mhz = center + i * FINDER_FINE_STEP;
        // Outside the band setMHZ() silently tunes 433.92, which would be shown as "928.xx".
        if (mhz < 280.0f || mhz > 928.0f) continue;
        rf_hop(mhz, narrow ? 0 : FINDER_FINE_BW);
        narrow = true;
        int rssi = rf_level(3);
        if (rssi > best.rssi) best = {mhz, rssi};
    }
    return best;
}

// What the search covers, one for each entry of range_limits. Only what is used in Italy and Europe: a
// shorter pass catches shorter presses. 280-348 MHz has no holes, because some remotes are off the
// predefined list. 387-468 MHz is only visited on the predefined frequencies.
struct HuntBand {
    float from, to;
    float stepTo;   // walked in HUNT_STEP steps from `from` up to here, 0 = no steps
    float listFrom; // then the predefined frequencies from here to `to`
};
static const HuntBand hunt_bands[] = {
    {280.f, 350.f, 348.f, 350.f},
    {387.f, 468.f, 0.f,   387.f},
    {863.f, 870.f, 870.f, 868.f},
};

bool rf_measure_near(const RfReading &heard, RfReading &found) {
    RfReading best = heard;
    bool filterSet = false;
    // Never climbs out of the band, towards the mobile phones above 870 MHz.
    const HuntBand *band = hunt_bands;
    while (heard.mhz > band->to && band < &hunt_bands[2]) band++;
    for (int pass = 0; pass < NEAR_PASSES; pass++) {
        const float center = best.mhz;
        for (int i = -NEAR_STEPS; i <= NEAR_STEPS && !EscPress && !SelPress; i++) {
            float mhz = center + i * FINDER_WIDE_STEP;
            if (mhz < band->from || mhz > band->to) continue;
            rf_hop(mhz, filterSet ? 0 : RF_HUNT_BW);
            filterSet = true;
            int rssi = rf_level(4);
            if (rssi > best.rssi) best = {mhz, rssi};
        }
        // Always twice: the pause between two frames can hide the right step once.
        if (pass > 0 && fabsf(best.mhz - center) < FINDER_WIDE_STEP / 2) break;
    }
    found = rf_measure_fine(best.mhz);
    const bool carrier = found.rssi >= best.rssi - NEAR_LOSS;
    Serial.printf(
        "Heard %.2f %d dBm, near %.2f %d dBm, narrow %.2f %d dBm: %s\n",
        heard.mhz, heard.rssi, best.mhz, best.rssi, found.mhz, found.rssi, carrier ? "carrier" : "no carrier"
    );
    return carrier;
}

// Most common frequencies for European remotes: visited more often than the others.
static const float hunt_priority_freqs[] = {433.920f, 868.350f};

// What Frequency Finder read last: the search starts there.
static float huntStart = 0.f;

void rf_hunt_start_from(float mhz) {
    if (!is_antenna_band(mhz)) huntStart = mhz;
}

// Inside the bands of the selected range? The Finder also reads outside of them.
static bool hunt_covers(float mhz) {
    const int range = bruceConfigPins.rfScanRange;
    for (int b = 0; b <= 2; b++)
        if ((range > 2 || range == b) && mhz >= hunt_bands[b].from && mhz <= hunt_bands[b].to) return true;
    return false;
}

void RfHunter::reset() {
    hits = 0;
    recheckLeft = 0;
}

void RfHunter::enterBand(int newBand) {
    band = newBand;
    bandMhz = hunt_bands[band].from;
    listIdx = range_limits[band][0];
}

// Walks a band in small steps, then its predefined frequencies.
float RfHunter::nextInBand() {
    const int range = bruceConfigPins.rfScanRange;
    const int lowest = range > 2 ? 0 : range;
    const int highest = range > 2 ? 2 : range;
    if (band < lowest || band > highest) {
        enterBand(lowest);
        startedAt = millis();
    }
    while (true) {
        const HuntBand &limits = hunt_bands[band];
        if (bandMhz <= limits.stepTo) {
            const float mhz = bandMhz;
            bandMhz += HUNT_STEP;
            return mhz;
        }
        while (listIdx <= range_limits[band][1]) {
            const float mhz = subghz_frequency_list[listIdx++];
            if (mhz >= limits.listFrom && mhz <= limits.to) return mhz;
        }
        if (band == highest && !timed) {
            timed = true;
            Serial.println("Search: whole range in " + String(millis() - startedAt) + " ms");
        }
        enterBand(band == highest ? lowest : band + 1);
    }
}

float RfHunter::next() {
    if (recheckLeft > 0) {
        recheckLeft--;
        return recheckFreq;
    }

    const int *limits = range_limits[bruceConfigPins.rfScanRange];
    const int count = sizeof(hunt_priority_freqs) / sizeof(hunt_priority_freqs[0]);
    if (priorityIdx < 0) {
        priorityIdx = 0;
        if (hunt_covers(huntStart)) {
            if (band < 0) Serial.println("Search: starts from " + String(huntStart) + " MHz");
            return huntStart;
        }
    }
    while (priorityIdx < count) {
        const float mhz = hunt_priority_freqs[priorityIdx++];
        if (mhz >= subghz_frequency_list[limits[0]] && mhz <= subghz_frequency_list[limits[1]]) return mhz;
    }
    if (++hopCount >= HUNT_PRIORITY_EVERY) {
        hopCount = 0;
        priorityIdx = -1;
    }
    return nextInBand();
}

// A strong transmitter is heard tens of MHz away, too far for rf_measure_near() to climb back:
// looks for the strongest point of the whole band.
static RfReading hunt_survey(const RfReading &heard) {
    RfReading best = heard;
    bool filterSet = false;
    for (const HuntBand &limits : hunt_bands) {
        if (heard.mhz < limits.from || heard.mhz > limits.to) continue;
        for (float mhz = limits.from; mhz <= limits.to && !EscPress && !SelPress; mhz += HUNT_SURVEY_STEP) {
            rf_hop(mhz, filterSet ? 0 : RF_HUNT_BW);
            filterSet = true;
            const int rssi = rf_level(3);
            if (rssi > best.rssi) best = {mhz, rssi};
        }
    }
    return best;
}

// The antenna can hear a harmonic better than the remote itself: the third one of 300-309 MHz falls in
// 900-928 MHz.
// Looks for a transmitter at a half and at a third of what was heard in the upper band.
static bool hunt_fundamental(const RfReading &heard, int threshold, RfReading &found) {
    if (heard.mhz < 779.f || bruceConfigPins.rfScanRange <= 2) return false;
    for (int n = 2; n <= 3; n++) {
        RfReading base;
        base.mhz = heard.mhz / n;
        if (base.mhz < 280.f) continue;
        rf_hop(base.mhz, RF_HUNT_BW);
        base.rssi = rf_level(20); // longer than the pause between two frames
        // A real 868 MHz transmitter is much weaker at 434.
        if (base.rssi >= threshold && base.rssi > heard.rssi - HUNT_BASE_LOSS && rf_measure_near(base, found))
            return true;
    }
    return false;
}

// Frequency Finder shows what it hears: this tells whether `heard` may be a harmonic, and of what. There
// has to be a carrier at a half or at a third of it. A phone or a real 868 MHz remote has none.
static bool harmonic_of(const RfReading &heard, int threshold, RfReading &real) {
    if (heard.mhz < HARMONIC_FROM_MHZ) return false;
    for (int n = 2; n <= 3; n++) {
        RfReading base;
        base.mhz = heard.mhz / n;
        if (base.mhz < 280.f) continue;
        rf_hop(base.mhz, RF_HUNT_BW);
        base.rssi = rf_level(20); // longer than the pause between two frames
        Serial.printf("Harmonic check: %.2f %d dBm, 1/%d %.2f %d dBm\n", heard.mhz, heard.rssi, n, base.mhz, base.rssi);
        if (base.rssi <= threshold - HARMONIC_MARGIN || base.rssi <= heard.rssi - HARMONIC_LOSS) continue;
        RfReading exact;
        if (rf_measure_near(base, exact) && fabsf(exact.mhz - base.mhz) < HARMONIC_TOLERANCE) {
            real = exact;
            return true;
        }
    }
    return false;
}

bool RfHunter::step(int threshold, RfReading &found) {
    last.mhz = next();
    rf_hop(last.mhz, RF_HUNT_BW);
    last.rssi = rf_level(3);
    tft.drawPixel(0, 0, 0); // To make sure CC1101 shared with TFT works properly
    if (last.rssi < threshold) {
        if (recheckLeft == 0) hits = 0; // it was a glitch
        return false;
    }

    heard[hits++] = last;
    // The same place comes round again only after a couple of seconds: insist now.
    recheckFreq = last.mhz;
    recheckLeft = HUNT_RECHECKS;
    if (hits < TRIES) return false;

    RfReading rough = heard[0];
    for (const RfReading &reading : heard)
        if (reading.rssi > rough.rssi) rough = reading;
    reset();
    // The wide filter also hears the neighbours: measure the real frequency.
    if (hunt_fundamental(rough, threshold, found) || rf_measure_near(rough, found)) return true;
    const RfReading strongest = hunt_survey(rough);
    if (strongest.mhz != rough.mhz && rf_measure_near(strongest, found)) return true;
    priorityIdx = -1; // the strong transmitter is often on one of these
    return false;
}

namespace {
// What Frequency Finder sweeps, in the order of its menu.
enum FinderSearch {
    SEARCH_FAST,   // the bands used by remotes in Europe, without holes except is_antenna_band()
    SEARCH_LOW,    // only 280-348 MHz: half the time of Fast, for very short presses
    SEARCH_ALL,    // every frequency the radio can tune, mobile phones included
    SEARCH_COMMON, // only the predefined frequencies
    SEARCH_COUNT
};
const char *const finderSearchNames[SEARCH_COUNT] = {"Fast", "Low", "All MHz", "Common"};

// The other two also hear the phones and the services: there a weak signal is rarely a remote.
static int default_threshold(int search) {
    return search == SEARCH_FAST || search == SEARCH_LOW ? FINDER_THRESHOLD : RF_HUNT_THRESHOLD;
}

// The antennas of the mobile phones, always on the air: several operators side by side, so the whole band is
// set aside at once.
static const float phone_antennas[][2] = {{758.f, 821.f}, {925.f, 960.f}};

// Places where something is always heard a little above the threshold, now and then, and no remote is
// expected. Only a strong signal is believed there.
static const float noisy_places[][2] = {
    {398.4f, 401.6f}, // probably made by the board: readings wander from 399.1 to 400.6, never above -66
    {phone_antennas[0][0], phone_antennas[0][1]},
    {phone_antennas[1][0], phone_antennas[1][1]},
};
#define NOISY_PLACE_MIN -55 // dBm

static bool is_noise(float mhz, int rssi) {
    if (rssi >= NOISY_PLACE_MIN) return false;
    for (const auto &place : noisy_places)
        if (mhz >= place[0] && mhz <= place[1]) return true;
    return false;
}

// Transmitters that never stop, such as the antennas of the mobile phones: the Finder would follow them and
// never look for a remote. They are set aside until they go silent. Some are several MHz wide, and their
// strongest point moves all the time: what counts is the stretch where the readings fall.
class FixedSignals {
public:
    String latest; // the last one set aside, to show it

    // For every reading above the threshold. True when its transmitter has just been set aside.
    bool heard(float mhz) {
        const unsigned long now = millis();
        const float from = min(current.from, mhz), to = max(current.to, mhz);
        const bool same = current.from > 0 && mhz > current.from - FIXED_JUMP && mhz < current.to + FIXED_JUMP &&
                          to - from < FIXED_WIDTH_MAX && now - heardAt < FIXED_PAUSE_MS;
        heardAt = now;
        if (!same) {
            current.from = current.to = mhz;
            since = now;
            return false;
        }
        current.from = from;
        current.to = to;
        if (now - since < FIXED_AFTER_MS) return false;
        for (const auto &band : phone_antennas) {
            if (from < band[0] - FIXED_SPAN || to > band[1] + FIXED_SPAN) continue;
            current.from = band[0];
            current.to = band[1];
        }
        Stretch *place = list;
        for (Stretch &entry : list)
            if (entry.from <= 0) place = &entry;
        *place = current;
        place->onAirAt = now;
        latest = to - from < 0.5f ? String(mhz, 2) : String(from, 1) + "-" + String(to, 1);
        current = Stretch();
        return true;
    }

    // For every step of a sweep: true when it only hears one of them.
    bool covers(float mhz, int rssi, int threshold) {
        bool covered = false;
        for (Stretch &entry : list) {
            if (entry.from <= 0 || mhz <= entry.from - FIXED_SPAN || mhz >= entry.to + FIXED_SPAN) continue;
            covered = true;
            // A little below the threshold too, or a level that swings around it would come back every time.
            if (rssi <= max(threshold - 10, -76)) continue;
            entry.onAir = true;
            entry.onAirAt = millis();
        }
        return covered;
    }

    // At the end of a whole sweep: a remote held for long was released, it can be found again.
    void swept() {
        for (Stretch &entry : list) {
            if (entry.from <= 0) continue;
            if (entry.onAir) entry.silentSweeps = 0;
            else if (++entry.silentSweeps >= FIXED_SILENT_SWEEPS && millis() - entry.onAirAt > FIXED_SILENT_MS)
                entry = Stretch();
            entry.onAir = false;
        }
        bool any = false;
        for (const Stretch &entry : list) any = any || entry.from > 0;
        if (!any) latest = "";
    }

private:
    struct Stretch {
        float from = 0.f, to = 0.f; // MHz
        bool onAir = false;
        int silentSweeps = 0;
        unsigned long onAirAt = 0;
    };
    Stretch list[FIXED_MAX];
    Stretch current; // where the current transmitter was heard so far
    unsigned long since = 0, heardAt = 0;
};

struct Finder {
    int threshold = default_threshold(SEARCH_FAST);
    FixedSignals fixed;
    RfReading shown;
    RfReading strongest; // of the last sweeps, also below the threshold
    RfReading noise;     // the same, not shown yet
    unsigned long shownAt = 0;
    RfQuickHop quick;
    int stepsOf = -1; // search the steps were prepared for
    bool again = false; // the last hit was heard more than once
    int hitStep = 0;    // where it was the strongest
    int peakRssi = 0;    // of the transmitter in `shown`
    bool live = false;
    int search = SEARCH_FAST;
    float history[FINDER_HISTORY] = {0};
    bool suspect[FINDER_HISTORY] = {false}; // may be harmonics
    RfReading real;         // the likely transmitter, when `shown` may be its harmonic
    int harmonicChecks = 0; // done on the current transmitter
    bool full = true;
    RfAlert alert;
    String lastInfo, lastPast;

    static bool interrupted() { return EscPress || SelPress; }

    void prepare() {
        if (stepsOf == search) return;
        stepsOf = search;
        std::vector<float> steps;
        if (search == SEARCH_COMMON) {
            for (int i = range_limits[3][0]; i <= range_limits[3][1]; i++) steps.push_back(subghz_frequency_list[i]);
        } else {
            // Whole bands, for remotes off the predefined list.
            const bool all = search == SEARCH_ALL;
            const float bands[][2] = {
                {280.f, 348.f}, {387.f, 464.f}, {all ? 779.f : 863.f, all ? 928.f : 870.f}
            };
            for (const auto &band : bands) {
                for (float mhz = band[0]; mhz <= band[1]; mhz += FINDER_WIDE_STEP)
                    if (all || !is_antenna_band(mhz)) steps.push_back(mhz);
                if (search == SEARCH_LOW) break;
            }
        }
        const unsigned long start = millis();
        quick.setSteps(steps);
        Serial.printf("Finder: %u steps ready in %lu ms\n", (unsigned)quick.size(), millis() - start);
    }

    // The strongest step of a sweep. Above the threshold it stops early and looks around that step.
    RfReading sweep() {
        prepare();
        quick.refreshNext();
        RfReading best;
        int at = 0, tail = 0;
        const int count = quick.size();
        // From a different step each time: with regular visits a remote that repeats its code at the same
        // pace is always found in its pauses.
        const int first = count ? esp_random() % count : 0;
        for (int n = 0; n < count && !interrupted(); n++) {
            const int i = (first + n) % count;
            alert.tick();
            if (n % 64 == 63) vTaskDelay(1); // leaves some time to the other tasks
            const int rssi = quick.read(i);
            if (fixed.covers(quick.mhz(i), rssi, threshold) || is_noise(quick.mhz(i), rssi)) continue;
            if (rssi > best.rssi) {
                best = {quick.mhz(i), rssi};
                at = i;
            }
            if (best.rssi >= threshold && ++tail > FINDER_WIDE_TAIL) break;
        }
        again = false;
        if (best.rssi < threshold) {
            if (!interrupted()) fixed.swept();
            return best;
        }
        hitStep = at;
        for (int pass = 0; pass < FINDER_NEAR_PASSES && !interrupted(); pass++) {
            for (int i = max(0, at - NEAR_STEPS); i <= min(count - 1, at + NEAR_STEPS); i++) {
                const int rssi = quick.read(i);
                if (fixed.covers(quick.mhz(i), rssi, threshold) || is_noise(quick.mhz(i), rssi)) continue;
                if (rssi >= threshold - FINDER_AGAIN) again = true;
                if (rssi <= best.rssi) continue;
                best = {quick.mhz(i), rssi};
                hitStep = i;
            }
        }
        return best;
    }

    // True when a step still reads as strong as before, but the exact measure, which calibrates the radio
    // again, has just heard nothing there: the saved calibration is not valid any more.
    bool isStale(const RfReading &rough) {
        for (int i = 0; i < FINDER_STALE_READS; i++)
            if (quick.read(hitStep) >= rough.rssi - FINDER_EXACT_LOSS) return true;
        return false;
    }

    // Starts the radio from scratch, as when the Finder is opened.
    bool restart() {
        Serial.println("Finder: readings not possible, the radio starts again");
        quick.release();
        deinitRfModule();
        quick.lost();
        stepsOf = -1;
        return initRfModule("rx", 433.92f);
    }

    // Exact frequency of a hit. A flash that is not heard a second time is not a remote.
    RfReading confirm(const RfReading &rough) {
        const RfReading exact = quick.fine(rough.mhz);
        const bool measured = exact.rssi >= rough.rssi - FINDER_EXACT_LOSS;
        Serial.printf(
            "Hit: %.2f %d dBm, exact %.2f %d dBm%s\n",
            rough.mhz, rough.rssi, exact.mhz, exact.rssi, measured ? "" : again ? ", short press" : ", flash: ignored"
        );
        if (measured) return {exact.mhz, max(exact.rssi, rough.rssi)};
        if (!again) return RfReading();
        if (isStale(rough)) {
            restart();
            return RfReading();
        }
        return rough;
    }

    void remember(float mhz) {
        if (history[0] > 0 && fabsf(history[0] - mhz) < FINDER_SAME_MHZ) {
            history[0] = mhz;
            suspect[0] = real.mhz > 0;
            return;
        }
        for (int i = FINDER_HISTORY - 1; i > 0; i--) {
            history[i] = history[i - 1];
            suspect[i] = suspect[i - 1];
        }
        history[0] = mhz;
        suspect[0] = real.mhz > 0;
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
            lastInfo = lastPast = "";
        }

        // Bright while the transmitter is on the air, dimmed when it is the last reading.
        tft.setTextSize(4);
        tft.setTextColor(live ? fg : dim, bg);
        // Same length with and without the mark, so that nothing is left on the screen.
        const String big = shown.mhz > 0 ? String(shown.mhz, 2) : String("---.--");
        tft.drawCentreString(" " + big + (real.mhz > 0 ? "*" : " "), tftWidth / 2, bigY, 1);

        // Next to it: how strong it is now, then how strong it was at most.
        const int levelX = tftWidth - BORDER_PAD_X - 10 - 4 * LW * FM;
        const int level = live ? shown.rssi : peakRssi;
        char text[8] = "    ";
        if (shown.mhz > 0) snprintf(text, sizeof(text), "%4d", level);
        tft.setTextSize(FM);
        tft.drawString(text, levelX, bigY, 1);
        tft.setTextSize(FP);
        tft.drawString(shown.mhz > 0 ? "dBm" : "   ", levelX + 4 * LW * FM - 3 * LW * FP, bigY + FM * LH + 2, 1);

        int width = live ? map(constrain(shown.rssi, FINDER_RSSI_MIN, FINDER_RSSI_MAX), FINDER_RSSI_MIN,
                               FINDER_RSSI_MAX, 0, barW)
                         : 0;
        tft.fillRect(barX, barY, width, barH, fg);
        tft.fillRect(barX + width, barY, barW - width, barH, bg);
        int mark = map(threshold, FINDER_RSSI_MIN, FINDER_RSSI_MAX, 0, barW);
        tft.drawFastVLine(barX + mark, barY, barH, dim);

        String info = "Hold the remote pressed, about 1 m away";
        if (real.mhz > 0) info = "* harmonic? It may really be " + String(real.mhz, 2) + " MHz";
        else if (live && shown.rssi > FINDER_TOO_CLOSE) info = "Too close, step back";
        else if (live) info = "Signal " + String(shown.rssi >= -50 ? "strong" : shown.rssi >= -65 ? "good" : "weak");
        else if (!fixed.latest.isEmpty()) info = fixed.latest + " MHz is always on: ignored";
        else if (strongest.mhz > 0)
            info = "Weak / noise " + String(strongest.mhz) + " MHz " + String(strongest.rssi) + " dBm (min " +
                   String(threshold) + ")";
        String past = "";
        for (int i = 0; i < FINDER_HISTORY && history[i] > 0; i++)
            past += (i ? "  " : "Last: ") + String(history[i], 2) + (suspect[i] ? "*" : "");
        drawCentred(info, barY + barH + 8, lastInfo);
        drawCentred(past, barY + barH + 22, lastPast);
    }

    void drawCentred(const String &text, int y, String &previous) {
        if (text == previous) return;
        previous = text;
        tft.fillRect(BORDER_PAD_X, y, tftWidth - 2 * BORDER_PAD_X, FP * LH, bruceConfig.bgColor);
        tft.setTextSize(FP);
        tft.setTextColor(bruceConfig.priColor, bruceConfig.bgColor);
        tft.drawCentreString(text, tftWidth / 2, y, 1);
    }

    static void capture(float mhz) {
        bool scan = false, record = false;
        options = {
            {"Scan/copy",  [&]() { scan = true; }  },
            {"Record RAW", [&]() { record = true; }},
            {"Back",       []() {}                 },
        };
        const String title = "Capture on " + String(mhz, 2);
        loopOptions(options, MENU_TYPE_REGULAR, title.c_str(), 0, false, false, 0, true, true);
        if (homeRequested()) return;
        if (scan) RFScan tool(mhz);
        if (record) {
            rf_raw_record(mhz);
            rf_set_session_fixed(false);
        }
    }

    // Returns false when the finder has to close.
    bool menu() {
        float captureOn = 0.f;
        alert.stop();
        options = {};
        // The likely real frequency first, when the reading may be a harmonic.
        for (const RfReading *reading : {&real, &shown}) {
            const float mhz = reading->mhz;
            if (mhz <= 0) continue;
            const String label = String(mhz, 2) + (reading == &real ? " (real?)" : "");
            options.push_back({"Capture on " + label, [&captureOn, mhz]() { captureOn = mhz; }});
        }
        options.push_back({"Threshold = " + String(threshold), [this]() {
                               static const int steps[] = {-55, -60, -65, RF_HUNT_THRESHOLD, -70, -75, -80, -85};
                               const int current = threshold;
                               threshold = steps[0]; // after the last one
                               for (const int step : steps) {
                                   if (step >= current) continue;
                                   threshold = step;
                                   break;
                               }
                               fixed = FixedSignals();
                           }});
        options.push_back({String("Search = ") + finderSearchNames[search], [this]() {
                               const bool untouched = threshold == default_threshold(search);
                               search = (search + 1) % SEARCH_COUNT;
                               if (untouched) threshold = default_threshold(search);
                               fixed = FixedSignals();
                           }});
        options.push_back({"Clear", [this]() {
                               shown = real = RfReading();
                               fixed = FixedSignals();
                               rf_hunt_start_from(0);
                               for (float &mhz : history) mhz = 0.f;
                           }});
        options.push_back({"Close Menu", []() {}});
        loopOptions(options, MENU_TYPE_REGULAR, "Finder", 0, false, false, 0, true, true);
        if (homeRequested()) return false;
        if (captureOn > 0) capture(captureOn);
        full = true;
        return !homeRequested();
    }

    void run() {
        if (!initRfModule("rx", 433.92f)) return;
        draw();
        while (true) {
            if (check(EscPress)) break;
            if (check(SelPress)) {
                quick.release();
                deinitRfModule();
                if (!menu() || !initRfModule("rx", 433.92f)) break;
                quick.lost();
                live = false;
                draw();
                continue;
            }
            // Follow the current transmitter, otherwise search every band.
            RfReading found;
            const bool wasLive = live;
            if (live) found = quick.fine(shown.mhz);
            else {
                found = sweep();
                if (found.rssi > noise.rssi) noise = found;
                if (found.rssi >= threshold && !interrupted()) found = confirm(found);
            }
            if (interrupted()) continue;
            // The fine measure can slide there from next to it.
            if (search == SEARCH_FAST && is_antenna_band(found.mhz)) found = RfReading();
            if (is_noise(found.mhz, found.rssi)) found = RfReading();

            const bool sameSignal = live && fabsf(found.mhz - shown.mhz) < FINDER_FINE_SPAN;
            live = found.rssi >= threshold;
            if (live) {
                alert.found();
                shown = found;
                if (!sameSignal || found.rssi > peakRssi) peakRssi = found.rssi;
                if (!sameSignal) {
                    real = RfReading();
                    harmonicChecks = 0;
                }
                if (real.mhz <= 0 && harmonicChecks < HARMONIC_CHECKS) {
                    harmonicChecks++;
                    quick.release();
                    if (harmonic_of(found, threshold, real))
                        Serial.println("Finder: " + String(found.mhz) + " may be a harmonic of " + String(real.mhz));
                }
                rf_hunt_start_from(real.mhz > 0 ? real.mhz : shown.mhz);
                remember(found.mhz);
                rf_history_add(
                    found.mhz,
                    found.rssi,
                    finderSearchNames[search],
                    real.mhz > 0 ? "* maybe " + String(real.mhz, 2) + " MHz" : String()
                );
                rf_history_flush();
                if (fixed.heard(found.mhz)) {
                    Serial.println("Finder: " + fixed.latest + " MHz is always on, set aside");
                    rf_hunt_start_from(0); // Scan/copy must not start from it either
                    live = false;
                }
            }
            if (!live && !wasLive && millis() - shownAt < FINDER_SHOW_MS) continue;
            shownAt = millis();
            strongest = noise;
            noise = RfReading();
            if (strongest.rssi > threshold - 20)
                Serial.println("Sweep: " + String(strongest.mhz) + " " + String(strongest.rssi) + "dBm");
            draw();
        }
        quick.release();
        deinitRfModule();
    }
};
} // namespace

void rf_frequency_finder() {
    if (bruceConfigPins.rfModule != CC1101_SPI_MODULE) {
        displayError("only for CC1101 module", true);
        return;
    }
    rf_history_begin("Finder");
    Finder finder;
    finder.run();
}
