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
// The weakest signal that Frequency Finder and Scan/copy believe at first. A remote half a meter away was heard at
// -67, the noise around 400 MHz up to -68.
#define RF_HUNT_THRESHOLD -67 // dBm

// Steps around `center` with a narrow filter and returns the strongest point.
RfReading rf_measure_fine(float center);
// Climbs from a frequency where something was heard to the transmitter, then measures it. Returns
// false when there is no carrier there, only the splatter of a strong transmitter further away.
bool rf_measure_near(const RfReading &heard, RfReading &found);

// Looks for a transmitter on the saved scan range. Shared by Scan/copy and Record RAW, so that both
// cover the same frequencies: the predefined ones, the space between them and, more often than the
// others, 433.92 and 868.35 MHz. One band at a time: every change of band switches the antenna, which
// takes longer than a hop. A remote held for 2 seconds is always visited.
class RfHunter {
public:
    static constexpr int TRIES = 3; // readings above the threshold before a signal is believed

    RfReading last; // latest frequency probed
    int hits = 0;   // readings above the threshold so far

    // Forgets a signal heard halfway. The position inside the range is kept.
    void reset();
    // Probes one frequency, about 5 ms. Returns true when a transmitter was found: `found` is then
    // its measured frequency. The radio has to be in RX, with the hopping profile.
    bool step(int threshold, RfReading &found);

private:
    RfReading heard[TRIES];
    int hopCount = 0; // hops since the last visit to the priority frequencies
    int priorityIdx = -1; // -1 = the last reading of Frequency Finder
    int band = -1;
    float bandMhz = 0.f; // next step inside the band
    int listIdx = 0;     // next predefined frequency of the band
    unsigned long startedAt = 0;
    bool timed = false; // the first pass over the whole range was logged
    float recheckFreq = 0.f; // where something was just heard
    int recheckLeft = 0;

    float next();
    float nextInBand();
    void enterBand(int newBand);
};

// Next searches of RfHunter visit this frequency first, and often. 0 = none. Not kept after a restart.
// Ignored between 390.4 and 395 MHz: only fixed antennas are heard there.
void rf_hunt_start_from(float mhz);

// Measures the frequency of a nearby transmitter: coarse sweep, then fine steps.
void rf_frequency_finder();

#endif
