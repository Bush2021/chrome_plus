#ifndef CHROME_PLUS_SRC_DIAGNOSTICS_H_
#define CHROME_PLUS_SRC_DIAGNOSTICS_H_

// Starts this process's part of the debug log: clears a log past 1 MiB, and in
// the browser logs the versions and the command line.
void LogProcessStart();

// Logs the system, the ini as read, and the third-party modules in the
// process, now and as they load. Only the browser that owns its profile logs
// these: a browser that hands its command line to a running one exits.
void LogBrowserDetails();

#endif  // CHROME_PLUS_SRC_DIAGNOSTICS_H_
