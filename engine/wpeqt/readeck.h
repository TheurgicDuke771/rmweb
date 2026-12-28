#pragma once
// Saving pages to a Readeck server: address handling and the stored connection (no Qt/WebKit -> host-testable).
//
// readeck.txt = "<server>\n<token>\n", mode 0600. The token comes from Readeck's own device sign-in (OAuth), so
// rmweb never sees the Readeck password. It is NOT encrypted: saving must work without a PIN. It is limited to
// bookmarks:write (add, change and delete bookmarks; no reading) and can be withdrawn in Readeck at any time.
#include <string>
#include <vector>
#include <sys/stat.h>
#include "profile.h"
#include "vault.h"   // originFromUrl

namespace rmweb {

struct Readeck { std::string server, token; bool connected() const { return !server.empty() && !token.empty(); } };

// What the user typed -> "https://host[:port][/path]" without a trailing slash; "" = not an address.
// Without a scheme: https, except for a bare IP address or localhost, which rarely has a certificate.
inline std::string readeckServer(std::string s) {
    const auto ws = " \t\r\n";
    const size_t a = s.find_first_not_of(ws);
    if (a == std::string::npos) return {};
    s = s.substr(a, s.find_last_not_of(ws) - a + 1);
    if (s.find("://") == std::string::npos) {
        const std::string host = s.substr(0, s.find_first_of(":/?#"));
        const bool ip = host.find('.') != std::string::npos && host.find_first_not_of("0123456789.") == std::string::npos;
        s = (ip || host == "localhost" ? "http://" : "https://") + s;
    }
    s = s.substr(0, s.find_first_of("?# "));
    while (!s.empty() && s.back() == '/') s.pop_back();
    return originFromUrl(s).empty() ? std::string() : s;
}

// Typing an address on an e-ink keyboard is slow: offer the server if a Readeck page was opened before.
inline std::string suggestReadeck(const std::vector<HistoryEntry>& hist) {
    for (const auto& h : hist)
        if (h.title.find("Readeck") != std::string::npos && h.url.find("readeck.org") == std::string::npos)
            if (std::string o = originFromUrl(h.url); !o.empty()) return o;
    return {};
}

inline Readeck loadReadeck(const std::string& dir) {
    const auto l = detail::readLines(dir + "/readeck.txt");
    return l.size() < 2 ? Readeck{} : Readeck{ l[0], l[1] };
}
inline bool saveReadeck(const std::string& dir, const Readeck& r) {
    const std::string p = dir + "/readeck.txt";
    return detail::atomicWrite(p, sanitizeField(r.server) + "\n" + sanitizeField(r.token) + "\n")
        && chmod(p.c_str(), 0600) == 0;
}
inline bool eraseReadeck(const std::string& dir) {
    const std::string p = dir + "/readeck.txt"; struct stat st;
    return stat(p.c_str(), &st) != 0 || std::remove(p.c_str()) == 0;
}

} // namespace rmweb
