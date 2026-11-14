// What hen_app.c and hen_dev.c (development builds) share.
#pragma once

#include <switch.h>

// Takes `flag` (and the value after it, if it has one) out of argv. Returns the value, "1" for
// a flag without one, or NULL when the flag was not given.
const char* hen_app_take_option(const char* flag, int hasValue);
// A line for the nxlink host and the log file that also works during exit, when stdout is closed.
void hen_app_trace(const char* msg);
// Where the program is loaded: log lines give code addresses as offsets from it.
u64 hen_app_module_base(void);

#if HEN_DEV
void hen_dev_options(void);       // userAppInit, before anything else reads argv
void hen_dev_report(void);        // userAppInit, once stdout works
void hen_dev_main_returned(void); // after main, while stdout still works
int hen_dev_release_stacks(void); // at exit; 1 when --hen-release-stacks did the release
#endif
