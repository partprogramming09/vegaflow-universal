#pragma once
// Pure: the folder an elevated daemon starts in, from the path of its own exe. No Windows calls, so it runs on the host.

#include <string>

namespace vegaflow {

// The folder part of `exe_path`: everything before the last separator. The separator is KEPT when it ends a drive root ("C:\x.exe" ->
// "C:\", never "C:", which means "the current folder of drive C") or is the very first character. A UNC path loses its last
// separator as usual ("\\srv\share\x.exe" -> "\\srv\share"). Empty when the path has no separator at all.
std::wstring LaunchDirectoryOf(const std::wstring& exe_path);

} // namespace vegaflow
