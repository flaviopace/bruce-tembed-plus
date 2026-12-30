#ifndef __RF_ALERT_H__
#define __RF_ALERT_H__

#define RF_ALERT_MS 10000

// Lights the LEDs and the screen for RF_ALERT_MS after a signal was found. The screen goes off again
// only if it was dimmed or off before, and nobody touched the board in the meantime.
class RfAlert {
public:
    ~RfAlert() { stop(); }
    void found(); // every call starts the time again
    void tick();  // to be called often: ends the alert when the time is over
    void stop();  // LEDs off now, the screen is left as it is

private:
    bool active = false;
    bool wasDark = false;
    unsigned long foundAt = 0;
    unsigned long wokeAt = 0; // previousMillis changes when a key is pressed
};

#endif
