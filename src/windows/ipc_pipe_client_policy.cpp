#include "windows/ipc_pipe_client_policy.hpp"

#include <cwctype>

namespace vegaflow::ipcclient {

namespace {
wchar_t Fold(wchar_t c) {
    if (c >= L'A' && c <= L'Z') return static_cast<wchar_t>(c - L'A' + L'a');
    if (c < 128) return c;
    return static_cast<wchar_t>(std::towlower(static_cast<wint_t>(c)));
}
} // namespace

bool SameImagePath(const std::wstring& a, const std::wstring& b) {
    if (a.empty() || b.empty() || a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (Fold(a[i]) != Fold(b[i])) return false;
    return true;
}

const char* ServerDistrustReason(const ServerFacts& server, const ClientFacts& client) {
    if (server.user_sid.empty() || client.user_sid.empty()) return "empty-user";
    if (server.owner_only) {
        if (server.user_sid != "S-1-5-32-544" && server.user_sid != "S-1-5-18") return "owner";
    } else {
        if (server.user_sid != client.user_sid && server.user_sid != "S-1-5-18") return "user";
        if (!server.elevated) return "not-elevated";
    }
    if (server.image_path.empty() || client.image_path.empty()) return "empty-image";
    if (!SameImagePath(server.image_path, client.image_path)) return "image";
    return "";
}

bool ServerTrusted(const ServerFacts& server, const ClientFacts& client) {
    return ServerDistrustReason(server, client)[0] == '\0';
}

bool BackoffPolicy::MayAttempt(uint64_t now_ms) const { return now_ms >= next_ms_; }

uint64_t BackoffPolicy::WaitMs(uint64_t now_ms) const { return now_ms >= next_ms_ ? 0 : next_ms_ - now_ms; }

void BackoffPolicy::OnFailure(uint64_t now_ms) {
    delay_ms_ = delay_ms_ == 0 ? kInitialMs : (delay_ms_ >= kMaxMs / 2 + 1 ? kMaxMs : delay_ms_ * 2);
    if (delay_ms_ > kMaxMs) delay_ms_ = kMaxMs;
    next_ms_ = now_ms + delay_ms_;
}

void BackoffPolicy::OnSuccess() {
    delay_ms_ = 0;
    next_ms_ = 0;
}

} // namespace vegaflow::ipcclient
