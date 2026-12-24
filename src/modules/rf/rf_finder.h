#ifndef __RF_FINDER_H__
#define __RF_FINDER_H__

// Retunes the CC1101 while receiving. The synthesizer is only calibrated on the
// IDLE -> RX transition, so a hop has to go through IDLE. `bandwidth` in kHz, 0 = keep.
void rf_hop(float mhz, float bandwidth = 0);

struct RfReading {
    float mhz = 0.f;
    int rssi = -100;
};

#define RF_HUNT_BW 650.0f // kHz, wide enough to hear between the predefined frequencies

// Strongest of a few RSSI samples: OOK signals are off part of the time.
int rf_level(int samples);
// Steps around `center` with a narrow filter and returns the strongest point.
RfReading rf_measure_fine(float center);
// Climbs from a frequency where something was heard to the transmitter, then measures it. A strong
// signal is heard several MHz away. `threshold` is the level that counts as a signal.
RfReading rf_measure_near(RfReading heard, int threshold);

// Measures the frequency of a nearby transmitter: coarse sweep, then fine steps.
void rf_frequency_finder();

#endif
