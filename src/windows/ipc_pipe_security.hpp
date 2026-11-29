#pragma once
// F6.3b: who may talk to the daemon through the named pipe. The pure parts (pipe name, SDDL text, the allow rule over
// plain facts) build and test on any host; reading the facts from real tokens exists only on Windows.

#include <cstdint>
#include <optional>
#include <string>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace vegaflow {

// Mandatory integrity levels (the last sub-authority of the token's integrity SID).
inline constexpr uint32_t kIntegrityMedium = 0x2000;

// What the daemon knows about itself.
struct DaemonFacts {
    std::string user_sid; // text SID of the daemon's token user
    uint32_t session_id = 0;
};

// What a connected client's token says. Nothing here comes from the bytes the client sent.
struct ClientFacts {
    std::string user_sid;
    bool is_admin_member = false; // the token has the Administrators group enabled
    uint32_t integrity_rid = 0;
    bool is_app_container = false;
    uint32_t session_id = 0;
};

// "\\.\pipe\VegaFlow-ipc-<sessionId>".
std::wstring PipeNameForSession(uint32_t session_id);

// DACL (SYSTEM and Administrators full, the daemon's user read+write, protected) plus a Medium mandatory label that
// forbids write-up. Empty string if `user_sid` is not a well-formed text SID (S-1-<digits and dashes>).
std::string BuildPipeSddl(const std::string& user_sid);

// True only if the client is the daemon's user (or an Administrator), at least Medium integrity, not an AppContainer
// and in the daemon's session.
bool ClientAllowed(const ClientFacts& client, const DaemonFacts& daemon);

// Why ClientAllowed said no, as a fixed word ("user", "integrity", "appcontainer", "session"), "" if allowed.
const char* ClientDenyReason(const ClientFacts& client, const DaemonFacts& daemon);

#ifdef _WIN32
// Text SID of the user of `token` (needs TOKEN_QUERY).
std::optional<std::string> TokenUserSidText(HANDLE token);
// The daemon's own facts (process token, process session).
std::optional<DaemonFacts> ReadDaemonFacts();
// Facts of a token opened by OpenThreadToken/OpenProcessToken with TOKEN_QUERY. For the Administrators test the token
// must be an impersonation token.
std::optional<ClientFacts> ReadClientFacts(HANDLE token);
#endif

} // namespace vegaflow
