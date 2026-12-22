#ifndef __RF_FINDER_H__
#define __RF_FINDER_H__

// Retunes the CC1101 while receiving. The synthesizer is only calibrated on the
// IDLE -> RX transition, so a hop has to go through IDLE. `bandwidth` in kHz, 0 = keep.
void rf_hop(float mhz, float bandwidth = 0);

// Measures the frequency of a nearby transmitter: coarse sweep, then fine steps.
void rf_frequency_finder();

#endif
