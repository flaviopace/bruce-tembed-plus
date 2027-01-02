#include "rf_quick.h"
#include "rf_utils.h"
#include <globals.h>

#define QUICK_SETTLE_US 200 // the level is right after this, with a filter of 325 kHz or more
#define QUICK_CALIBRATION_US 1500
#define QUICK_GAIN 0x80 // AGCCTRL2: a low target level (24 dB), reached at once. The usual 42 dB takes 2 ms
#define QUICK_ANTENNA_MS 2
#define AUTOCAL_ON 0x18 // MCSM0
#define AUTOCAL_OFF 0x08
#define FINE_BW 325.f
#define FINE_STEP 0.1f // MHz
#define FINE_STEPS 5   // on each side
#define FINE_PASSES 10

static int antenna_of(float mhz) { return mhz <= 350 ? 0 : mhz < 468 ? 1 : 2; } // as in setMHZ()

void RfQuickHop::autoCalibration(bool on) {
    ELECHOUSE_cc1101.setSidle();
    ELECHOUSE_cc1101.SpiWriteReg(CC1101_MCSM0, on ? AUTOCAL_ON : AUTOCAL_OFF);
    test0 = offset = -1; // setMHZ() writes them too
}

void RfQuickHop::activate() {
    if (active) return;
    active = true;
    bandwidth = 0.f;
    antenna = -1;
    normalGain = ELECHOUSE_cc1101.SpiReadReg(CC1101_AGCCTRL2);
    autoCalibration(false);
    ELECHOUSE_cc1101.SpiWriteReg(CC1101_AGCCTRL2, QUICK_GAIN);
}

void RfQuickHop::release() {
    if (!active) return;
    active = false;
    autoCalibration(true);
    ELECHOUSE_cc1101.SpiWriteReg(CC1101_AGCCTRL2, normalGain);
}

void RfQuickHop::setBandwidth(float khz) {
    if (bandwidth == khz) return;
    bandwidth = khz;
    ELECHOUSE_cc1101.setSidle();
    ELECHOUSE_cc1101.setRxBW(khz);
}

RfQuickHop::Step RfQuickHop::calibrated(float mhz) {
    Step step;
    step.mhz = mhz;
    autoCalibration(true);
    rf_hop(mhz);
    antenna = antenna_of(mhz);
    delayMicroseconds(QUICK_CALIBRATION_US);
    ELECHOUSE_cc1101.setSidle();
    for (int i = 0; i < 3; i++) {
        step.freq[i] = ELECHOUSE_cc1101.SpiReadReg(CC1101_FREQ2 + i);
        step.cal[i] = ELECHOUSE_cc1101.SpiReadReg(CC1101_FSCAL3 + i);
    }
    step.test0 = ELECHOUSE_cc1101.SpiReadReg(CC1101_TEST0);
    step.offset = ELECHOUSE_cc1101.SpiReadReg(CC1101_FSCTRL0);
    autoCalibration(false);
    return step;
}

void RfQuickHop::setSteps(const std::vector<float> &list) {
    activate();
    setBandwidth(RF_HUNT_BW);
    steps.clear();
    steps.reserve(list.size());
    for (const float mhz : list) {
        steps.push_back(calibrated(mhz));
        if (steps.size() % 16 == 0) vTaskDelay(1);
    }
    refreshed = 0;
}

void RfQuickHop::refreshNext() {
    if (steps.empty()) return;
    activate();
    refreshed = (refreshed + 1) % steps.size();
    steps[refreshed] = calibrated(steps[refreshed].mhz);
}

void RfQuickHop::hop(const Step &step) {
    ELECHOUSE_cc1101.setSidle();
    uint8_t freq[3] = {step.freq[0], step.freq[1], step.freq[2]};
    uint8_t cal[3] = {step.cal[0], step.cal[1], step.cal[2]};
    ELECHOUSE_cc1101.SpiWriteBurstReg(CC1101_FREQ2, freq, 3);
    ELECHOUSE_cc1101.SpiWriteBurstReg(CC1101_FSCAL3, cal, 3);
    if (step.test0 != test0) ELECHOUSE_cc1101.SpiWriteReg(CC1101_TEST0, test0 = step.test0);
    if (step.offset != offset) ELECHOUSE_cc1101.SpiWriteReg(CC1101_FSCTRL0, offset = step.offset);
    ELECHOUSE_cc1101.SpiStrobe(CC1101_SRX);
    delayMicroseconds(QUICK_SETTLE_US);
}

int RfQuickHop::read(size_t i) {
    activate();
    setBandwidth(RF_HUNT_BW);
    const Step &step = steps[i];
    if (antenna_of(step.mhz) != antenna) {
        ELECHOUSE_cc1101.setSidle();
        setMHZ(step.mhz, QUICK_ANTENNA_MS);
        antenna = antenna_of(step.mhz);
        test0 = offset = -1;
    }
    hop(step);
    return ELECHOUSE_cc1101.getRssi();
}

RfReading RfQuickHop::fine(float center) {
    activate();
    setBandwidth(FINE_BW);
    Step step = calibrated(center); // good for its neighbours too
    const int count = 2 * FINE_STEPS + 1;
    int best[count];
    for (int &level : best) level = -200;
    // Every step again and again, keeping its strongest level: a pause of the remote cannot hide one.
    for (int pass = 0; pass < FINE_PASSES && !EscPress && !SelPress; pass++) {
        for (int i = 0; i < count; i++) {
            const float mhz = center + (i - FINE_STEPS) * FINE_STEP;
            if (mhz < 280.f || mhz > 928.f) continue;
            const uint32_t word = lroundf(mhz * 65536.f / 26.f);
            step.freq[0] = word >> 16;
            step.freq[1] = word >> 8;
            step.freq[2] = word;
            hop(step);
            best[i] = max(best[i], ELECHOUSE_cc1101.getRssi());
        }
    }
    int top = 0;
    for (int i = 1; i < count; i++)
        if (best[i] > best[top]) top = i;
    // The filter is flat on a few steps: the transmitter is in the middle of them.
    float sum = 0.f, weights = 0.f;
    for (int i = 0; i < count; i++) {
        const int weight = best[i] - best[top] + 7;
        if (weight <= 0) continue;
        sum += weight * i;
        weights += weight;
    }
    RfReading found;
    found.mhz = center + (sum / weights - FINE_STEPS) * FINE_STEP;
    found.rssi = best[top];
    return found;
}
