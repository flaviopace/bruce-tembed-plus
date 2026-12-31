#ifndef RF_RECORD_H
#define RF_RECORD_H

#include "core/display.h"
#include "emit.h"
#include "save.h"
#include "structs.h"

// startFreq > 0: record there, without searching.
void rf_raw_record(float startFreq = 0.f);
int rf_raw_record_options();

#endif
