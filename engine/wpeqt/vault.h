#pragma once
// Saved logins, encrypted under a PIN (no Qt/WebKit -> host-unit-testable; needs libcrypto 3).
//
// vault.bin = "RMWV1" | log2N | r | p | salt[16] | iv[12] | tag[16] | AES-256-GCM(entries)
// The key is scrypt(PIN, salt). Everything before the tag is authenticated (AAD), and site names are
// encrypted along with the logins. No key and no PIN is ever stored: a forgotten PIN loses the logins.
// What this does NOT protect against: someone who copies the file can try PINs on a fast computer, so a
// long PIN with letters matters. While unlocked, the logins are in this process's memory.
#include <algorithm>
#include <cstdint>
#include <ctime>
#include <string>
#include <vector>
#include <sys/stat.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include "profile.h"

namespace rmweb {

// "https://example.com" — logins are kept per scheme AND host, so an http copy of a site (anyone on the
// network can fake one) is never offered its https password. Empty = not a web page: never save or fill.
inline std::string originFromUrl(const std::string& url) {
    const size_t s = url.find("://");
    if (s == std::string::npos) return {};
    const std::string scheme = url.substr(0, s);
    if (scheme != "https" && scheme != "http") return {};
    std::string host = url.substr(s + 3, url.find_first_of("/?#\\", s + 3) - (s + 3));
    if (const size_t at = host.rfind('@'); at != std::string::npos) host.erase(0, at + 1);
    return host.empty() ? std::string() : scheme + "://" + host;
}

struct Login { std::string origin, user, pass; };

class Vault {
public:
    static constexpr size_t kMinPin = 6;       // characters
    static constexpr int kFreeTries = 5;       // wrong PINs before each further try has to wait
    enum class Open { Ok, WrongPin, Wait, Error };

    explicit Vault(int log2N = 17) : m_log2N(log2N) {}   // 2^17, r 8 = 128 MB per try (OWASP's scrypt setting)
    ~Vault() { lock(); }
    Vault(const Vault&) = delete;
    Vault& operator=(const Vault&) = delete;

    void setDir(const std::string& dir) { m_dir = dir; }
    bool exists() const { struct stat st; return stat(path().c_str(), &st) == 0; }
    bool unlocked() const { return !m_key.empty(); }
    size_t size() const { return m_logins.size(); }

    // New vault under this PIN, holding `initial`. Refuses to replace an existing one.
    bool create(const std::string& pin, std::vector<Login> initial = {}) {
        if (exists() || pin.size() < kMinPin) return false;
        lock();
        m_head.assign(kMagic, 5);
        m_head += char(m_log2N); m_head += char(kR); m_head += char(kP);
        std::string salt(kSalt, '\0');
        if (RAND_bytes(u8(salt), int(kSalt)) != 1) return false;
        m_head += salt;
        if (!derive(pin, m_head, m_key)) { lock(); return false; }
        m_logins = std::move(initial);
        if (!save()) { lock(); return false; }
        std::remove(triesPath().c_str());
        return true;
    }

    // waitSecs (Open::Wait): how long until the next try is allowed.
    Open open(const std::string& pin, long now = long(time(nullptr)), long* waitSecs = nullptr) {
        const Tries t = loadTries();
        if (t.until > now) { if (waitSecs) *waitSecs = t.until - now; return Open::Wait; }
        std::string file;
        if (!slurp(path(), file) || file.size() < kHead + kIv + kTag || file.compare(0, 5, kMagic, 5) != 0)
            return Open::Error;
        // Count the try BEFORE checking it: killing the browser mid-check must not give a free one.
        const int fails = t.fails + 1;
        const long delay = fails < kFreeTries ? 0 : std::min(3600L, 60L << std::min(fails - kFreeTries, 6));
        if (!detail::atomicWrite(triesPath(), std::to_string(fails) + " " + std::to_string(now + delay) + "\n"))
            return Open::Error;
        lock();
        std::string plain;
        const std::string head = file.substr(0, kHead);
        if (!derive(pin, head, m_key)) { lock(); return Open::Error; }
        const bool good = crypt(false, m_key, head, file.substr(kHead, kIv), file.substr(kHead + kIv + kTag),
                                file.substr(kHead + kIv, kTag), plain) && parse(plain);
        wipe(plain);
        if (!good) { lock(); return Open::WrongPin; }   // or a damaged file: GCM cannot tell them apart
        m_head = head;
        std::remove(triesPath().c_str());
        return Open::Ok;
    }
    int triesLeft() const { return std::max(0, kFreeTries - loadTries().fails); }

    void lock() {
        wipe(m_key);
        for (auto& l : m_logins) wipe(l.pass);
        m_logins.clear();
    }

    const Login* find(const std::string& origin) const {
        if (!origin.empty()) for (const auto& l : m_logins) if (l.origin == origin) return &l;
        return nullptr;
    }
    // One login per site, newest wins. False = not saved (locked, nothing to save, or the write failed).
    bool put(const std::string& origin, const std::string& user, const std::string& pass) {
        if (!unlocked() || origin.empty() || pass.empty()) return false;
        for (auto& l : m_logins) if (l.origin == origin) {
            if (l.pass == pass && (user.empty() || l.user == user)) return true;
            if (!user.empty()) l.user = user;   // a password-only page (two-step login) keeps the known name
            wipe(l.pass); l.pass = pass;
            return save();
        }
        m_logins.push_back({ origin, user, pass });
        return save();
    }
    bool destroy() {
        lock();
        std::remove(triesPath().c_str());
        return !exists() || std::remove(path().c_str()) == 0;
    }

private:
    static constexpr const char* kMagic = "RMWV1";
    static constexpr int kR = 8, kP = 1;
    static constexpr size_t kSalt = 16, kIv = 12, kTag = 16, kKey = 32, kHead = 5 + 3 + kSalt;
    struct Tries { int fails = 0; long until = 0; };

    int m_log2N;
    std::string m_dir, m_key, m_head;
    std::vector<Login> m_logins;

    std::string path() const { return m_dir + "/vault.bin"; }
    std::string triesPath() const { return m_dir + "/vault-tries.txt"; }
    static unsigned char* u8(std::string& s) { return reinterpret_cast<unsigned char*>(&s[0]); }
    static const unsigned char* u8(const std::string& s) { return reinterpret_cast<const unsigned char*>(s.data()); }
    static void wipe(std::string& s) { if (!s.empty()) OPENSSL_cleanse(&s[0], s.size()); s.clear(); }

    static bool slurp(const std::string& p, std::string& out) {
        std::ifstream f(p, std::ios::binary);
        if (!f) return false;
        out.assign(std::istreambuf_iterator<char>(f), {});
        return !f.bad();
    }
    Tries loadTries() const {
        Tries t; std::ifstream f(triesPath());
        if (!(f >> t.fails >> t.until) || t.fails < 0) return {};
        return t;
    }
    static bool derive(const std::string& pin, const std::string& head, std::string& key) {
        const int log2N = static_cast<unsigned char>(head[5]), r = static_cast<unsigned char>(head[6]),
                  p = static_cast<unsigned char>(head[7]);
        if (log2N < 10 || log2N > 18 || r != kR || p != kP) return false;   // a tampered header must not eat all RAM
        key.assign(kKey, '\0');
        // maxmem must be explicit: OpenSSL's default (32 MB) refuses these parameters.
        return EVP_PBE_scrypt(pin.data(), pin.size(), u8(head) + 8, kSalt, uint64_t(1) << log2N, uint64_t(r),
                              uint64_t(p), uint64_t(300) << 20, u8(key), kKey) == 1;
    }
    static bool crypt(bool enc, const std::string& key, const std::string& aad, const std::string& iv,
                      const std::string& in, std::string tag, std::string& out, std::string* tagOut = nullptr) {
        EVP_CIPHER_CTX* c = EVP_CIPHER_CTX_new();
        if (!c) return false;
        out.assign(in.size() + 16, '\0');
        int n = 0, m = 0;
        bool ok = EVP_CipherInit_ex(c, EVP_aes_256_gcm(), nullptr, u8(key), u8(iv), enc ? 1 : 0) == 1   // 12-byte IV = default
               && EVP_CipherUpdate(c, nullptr, &n, u8(aad), int(aad.size())) == 1
               && EVP_CipherUpdate(c, u8(out), &n, u8(in), int(in.size())) == 1
               && (enc || EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_AEAD_SET_TAG, int(kTag), &tag[0]) == 1)
               && EVP_CipherFinal_ex(c, u8(out) + n, &m) == 1;
        if (ok && enc) {
            tagOut->assign(kTag, '\0');
            ok = EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_AEAD_GET_TAG, int(kTag), &(*tagOut)[0]) == 1;
        }
        EVP_CIPHER_CTX_free(c);
        if (ok) out.resize(size_t(n + m)); else wipe(out);   // unauthenticated plaintext never leaves here
        return ok;
    }
    bool save() const {
        std::string plain, iv(kIv, '\0'), body, tag;
        for (const auto& l : m_logins) for (const std::string* s : { &l.origin, &l.user, &l.pass }) {
            for (int i = 0; i < 4; ++i) plain += char((s->size() >> (8 * i)) & 0xff);
            plain += *s;
        }
        const bool ok = RAND_bytes(u8(iv), int(kIv)) == 1   // a fresh IV for every write: GCM breaks on reuse
                     && crypt(true, m_key, m_head, iv, plain, std::string(kTag, '\0'), body, &tag)
                     && detail::atomicWrite(path(), m_head + iv + tag + body);
        wipe(plain);
        if (ok) chmod(path().c_str(), 0600);
        return ok;
    }
    bool parse(const std::string& plain) {
        std::vector<std::string> f; size_t at = 0;
        while (at < plain.size()) {
            if (plain.size() - at < 4) return false;
            size_t n = 0;
            for (int i = 0; i < 4; ++i) n |= size_t(static_cast<unsigned char>(plain[at + size_t(i)])) << (8 * i);
            at += 4;
            if (plain.size() - at < n) return false;
            f.push_back(plain.substr(at, n)); at += n;
        }
        if (f.size() % 3) return false;
        for (size_t i = 0; i < f.size(); i += 3) {
            m_logins.push_back({ f[i], f[i + 1], f[i + 2] });
            wipe(f[i + 2]);
        }
        return true;
    }
};

} // namespace rmweb
