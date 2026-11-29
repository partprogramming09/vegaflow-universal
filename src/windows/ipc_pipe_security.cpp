#include "windows/ipc_pipe_security.hpp"

#ifdef _WIN32
#include <sddl.h>

#include <vector>

#include "windows/unique_handle.hpp"
#endif

namespace vegaflow {

std::wstring PipeNameForSession(uint32_t session_id) {
    return L"\\\\.\\pipe\\VegaFlow-ipc-" + std::to_wstring(session_id);
}

namespace {

bool WellFormedSid(const std::string& s) {
    if (s.size() < 5 || s.size() > 184 || s.compare(0, 4, "S-1-") != 0) return false;
    bool last_dash = true; // after "S-1-" a digit must come
    for (size_t i = 4; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '-') {
            if (last_dash) return false;
            last_dash = true;
        } else if (c >= '0' && c <= '9') {
            last_dash = false;
        } else {
            return false;
        }
    }
    return !last_dash;
}

} // namespace

std::string BuildPipeSddl(const std::string& user_sid) {
    if (!WellFormedSid(user_sid)) return {};
    return "O:BAD:P(A;;GA;;;SY)(A;;0x0012019b;;;" + user_sid + ")S:(ML;;NWNR;;;ME)";
}

const char* ClientDenyReason(const ClientFacts& c, const DaemonFacts& d) {
    if (c.is_app_container) return "appcontainer";
    if (c.is_restricted) return "restricted";
    if (c.session_id != d.session_id) return "session";
    if (c.integrity_rid < kIntegrityMedium) return "integrity";
    if (d.user_sid.empty() || (c.user_sid != d.user_sid && c.user_sid != "S-1-5-18")) return "user";
    return "";
}

bool ClientAllowed(const ClientFacts& client, const DaemonFacts& daemon) {
    return ClientDenyReason(client, daemon)[0] == '\0';
}

#ifdef _WIN32

namespace {

std::optional<std::vector<BYTE>> QueryToken(HANDLE token, TOKEN_INFORMATION_CLASS cls) {
    DWORD needed = 0;
    GetTokenInformation(token, cls, nullptr, 0, &needed);
    if (needed == 0 || needed > 4096) return std::nullopt;
    std::vector<BYTE> buf(needed);
    if (!GetTokenInformation(token, cls, buf.data(), needed, &needed)) return std::nullopt;
    return buf;
}

} // namespace

std::optional<std::string> TokenUserSidText(HANDLE token) {
    const auto buf = QueryToken(token, TokenUser);
    if (!buf) return std::nullopt;
    LPSTR text = nullptr;
    if (!ConvertSidToStringSidA(reinterpret_cast<const TOKEN_USER*>(buf->data())->User.Sid, &text)) return std::nullopt;
    std::string out(text);
    LocalFree(text);
    return out;
}

std::optional<DaemonFacts> ReadDaemonFacts() {
    UniqueHandle token;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, token.put())) return std::nullopt;
    DaemonFacts facts;
    auto sid = TokenUserSidText(token.get());
    if (!sid) return std::nullopt;
    facts.user_sid = *sid;
    if (!ProcessIdToSessionId(GetCurrentProcessId(), reinterpret_cast<DWORD*>(&facts.session_id))) return std::nullopt;
    return facts;
}

std::optional<ClientFacts> ReadClientFacts(HANDLE token) {
    ClientFacts facts;
    auto sid = TokenUserSidText(token);
    if (!sid) return std::nullopt;
    facts.user_sid = *sid;

    const auto integrity = QueryToken(token, TokenIntegrityLevel);
    if (!integrity) return std::nullopt;
    PSID label = reinterpret_cast<const TOKEN_MANDATORY_LABEL*>(integrity->data())->Label.Sid;
    const UCHAR count = *GetSidSubAuthorityCount(label);
    if (count == 0) return std::nullopt;
    facts.integrity_rid = *GetSidSubAuthority(label, static_cast<DWORD>(count - 1));

    DWORD app_container = 0, len = 0;
    if (!GetTokenInformation(token, TokenIsAppContainer, &app_container, sizeof(app_container), &len)) return std::nullopt;
    facts.is_app_container = app_container != 0;

    // IsTokenRestricted equivalent for a token handle: a restricted token (CreateRestrictedToken) of the same user at Medium
    // integrity is a sandboxed process; it must not reach the elevated daemon's orders.
    DWORD restricted = 0;
    if (!GetTokenInformation(token, TokenIsRestricted, &restricted, sizeof(restricted), &len)) return std::nullopt;
    facts.is_restricted = restricted != 0;

    DWORD session = 0;
    if (!GetTokenInformation(token, TokenSessionId, &session, sizeof(session), &len)) return std::nullopt;
    facts.session_id = session;

    return facts;
}

#endif // _WIN32

} // namespace vegaflow
