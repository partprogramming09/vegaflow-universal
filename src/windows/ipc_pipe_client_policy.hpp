#pragma once
// F6.4a: the pure rules of the pipe client (no Windows, tests run on the host): whether the process that owns the pipe
// is the daemon we expect (anti pipe squatting), and when a dropped connection may be tried again.

#include <cstdint>
#include <string>

namespace vegaflow::ipcclient {

// What the client reads about the process on the other end of the pipe (token and image), never from bytes it sent.
struct ServerFacts {
    bool elevated = false;     // TokenElevation of its token
    std::string user_sid;      // text SID of its token user
    std::wstring image_path;   // QueryFullProcessImageNameW
    // Plan B (security review F6 #8): the token of the daemon could not be opened (Medium -> High gives ERROR_ACCESS_DENIED).
    // Then `user_sid` is the OWNER of the pipe object (the daemon creates it with owner Administrators, which a process
    // that is not elevated cannot assign itself) and `elevated` is not known.
    bool owner_only = false;
};

// The same facts about the client itself. GUI and daemon are one .exe, so the images must be the same file.
struct ClientFacts {
    std::string user_sid;
    std::wstring image_path;
};

// Why the server is not trusted, as a fixed word ("empty-user", "user", "owner", "not-elevated", "empty-image", "image"), "" if it is.
// The server may run as the client's user or as SYSTEM (symmetric with the pipe server, which admits SYSTEM clients). With
// owner_only the user check becomes: the pipe is owned by Administrators (S-1-5-32-544) or SYSTEM; the image must match anyway.
const char* ServerDistrustReason(const ServerFacts& server, const ClientFacts& client);
bool ServerTrusted(const ServerFacts& server, const ClientFacts& client);

// Windows path equality: same text without regard to case (no normalization of the path itself). Empty never equals anything.
bool SameImagePath(const std::wstring& a, const std::wstring& b);

// Exponential back-off for reconnecting: after each failure the next try waits 250 ms, 500, 1 s, 2 s, 4 s, then 5 s at most;
// a success starts over. The clock is the caller's (milliseconds from any monotonic origin), so tests drive it by hand.
class BackoffPolicy {
public:
    static constexpr uint32_t kInitialMs = 250;
    static constexpr uint32_t kMaxMs = 5000;

    // True if enough time has passed since the last failure (always true before any failure).
    bool MayAttempt(uint64_t now_ms) const;
    // Milliseconds until the next attempt is allowed (0 = now).
    uint64_t WaitMs(uint64_t now_ms) const;
    void OnFailure(uint64_t now_ms);
    void OnSuccess();
    uint32_t delay_ms() const { return delay_ms_; } // the wait that follows the last failure (0 = none yet)

private:
    uint32_t delay_ms_ = 0;
    uint64_t next_ms_ = 0;
};

} // namespace vegaflow::ipcclient
