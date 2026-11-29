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

// The access a client must ask for in CreateFileW (not GENERIC_READ | GENERIC_WRITE: that includes FILE_CREATE_PIPE_INSTANCE,
// which the DACL withholds), with SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION. It is the mask of BuildPipeSddl.
inline constexpr uint32_t kPipeClientAccess = 0x0012019b;

// What the daemon knows about itself.
struct DaemonFacts {
    std::string user_sid; // text SID of the daemon's token user
    uint32_t session_id = 0;
};

// What a connected client's token says. Nothing here comes from the bytes the client sent.
struct ClientFacts {
    std::string user_sid;
    uint32_t integrity_rid = 0;
    bool is_app_container = false;
    uint32_t session_id = 0;
    bool is_restricted = false; // TokenIsRestricted: a CreateRestrictedToken sandbox of the same user
};

// "\\.\pipe\VegaFlow-ipc-<sessionId>".
std::wstring PipeNameForSession(uint32_t session_id);

// Owner Administrators; protected DACL with SYSTEM full and the daemon's user with the explicit mask 0x0012019b (read and
// write data, attributes, READ_CONTROL, SYNCHRONIZE; no FILE_CREATE_PIPE_INSTANCE); a Medium mandatory label that forbids
// write-up and read-up, so a Low-integrity process cannot even open the pipe. Empty string if `user_sid` is not a
// well-formed text SID (S-1-<digits and dashes>).
std::string BuildPipeSddl(const std::string& user_sid);

// True only if the client is the daemon's user or SYSTEM (S-1-5-18), at least Medium integrity, not an AppContainer,
// not a restricted token (CreateRestrictedToken) and in the daemon's session. Another administrator is refused.
bool ClientAllowed(const ClientFacts& client, const DaemonFacts& daemon);

// Why ClientAllowed said no, as a fixed word ("user", "integrity", "appcontainer", "restricted", "session"), "" if allowed.
const char* ClientDenyReason(const ClientFacts& client, const DaemonFacts& daemon);

#ifdef _WIN32
// Text SID of the user of `token` (needs TOKEN_QUERY).
std::optional<std::string> TokenUserSidText(HANDLE token);
// The daemon's own facts (process token, process session).
std::optional<DaemonFacts> ReadDaemonFacts();
// Facts of a token opened with TOKEN_QUERY; an identification-level impersonation token is enough.
std::optional<ClientFacts> ReadClientFacts(HANDLE token);
#endif

} // namespace vegaflow
