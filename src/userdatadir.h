#ifndef CHROME_PLUS_SRC_USERDATADIR_H_
#define CHROME_PLUS_SRC_USERDATADIR_H_

#include <string>

// Returns an ID shared by every path to a directory, empty when it can't be
// opened.
std::wstring GetDirectoryId(const std::wstring& path);

// Blocks until this process owns its user data directory as the browser, and
// returns the directory's ID. A `--portable` process that hands its command
// line to the running browser never does, so call it on a thread of its own.
std::wstring WaitForOwnedUserDataDirId();

#endif  // CHROME_PLUS_SRC_USERDATADIR_H_
