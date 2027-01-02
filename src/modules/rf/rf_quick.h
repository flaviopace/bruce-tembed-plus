#ifndef __RF_QUICK_H__
#define __RF_QUICK_H__

#include "rf_finder.h"
#include <stdint.h>
#include <vector>

// A list of frequencies visited in about 0.4 ms each, instead of 3: a short press is heard far more often.
// Two things made it slow. The radio calibrates itself at every hop (0.8 ms): here each step is calibrated
// once, and its values are written back. Then its level takes 2 ms to settle, and until then it reads about
// -75 dBm everywhere: with a lower target for the gain control it is right after 0.2 ms, and the noise
// reads about -95.
class RfQuickHop {
public:
    void setSteps(const std::vector<float> &list); // calibrates them all, about 2 ms each
    size_t size() const { return steps.size(); }
    float mhz(size_t i) const { return steps[i].mhz; }

    int read(size_t i); // dBm
    // Exact frequency of what is heard around `center`. About 45 ms: two frames of a remote.
    RfReading fine(float center);
    // One step for each call, so that the calibration follows the temperature.
    void refreshNext();

    void release(); // before rf_hop() is used by others
    void lost() { active = false; } // the radio was initialised again

private:
    struct Step {
        float mhz;
        uint8_t freq[3], cal[3], test0, offset;
    };
    std::vector<Step> steps;
    size_t refreshed = 0;
    bool active = false;
    float bandwidth = 0.f;
    int antenna = -1;
    int test0 = -1, offset = -1; // last values written
    uint8_t normalGain = 0;

    void activate();
    void setBandwidth(float khz);
    void autoCalibration(bool on);
    Step calibrated(float mhz);
    void hop(const Step &step);
};

#endif
