// Host test for vault.h (saved logins under a PIN). Built with libcrypto by scripts/run-tests.sh.
#include "../engine/wpeqt/vault.h"
#include <cassert>
#include <cstdio>
#include <sys/stat.h>
using namespace rmweb;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); return 1; } } while (0)

static std::string slurpFile(const std::string& p) {
    std::ifstream f(p, std::ios::binary); return { std::istreambuf_iterator<char>(f), {} };
}
static void spit(const std::string& p, const std::string& d) { std::ofstream(p, std::ios::binary) << d; }

int main() {
    char tmpl[] = "/tmp/rmweb-vault-XXXXXX"; const std::string dir = mkdtemp(tmpl), file = dir + "/vault.bin";
    using Open = Vault::Open;
    const int fast = 10;   // cheap scrypt for the tests; the real cost is covered once below

    CHECK(originFromUrl("https://www.nytimes.com/a?b") == "https://www.nytimes.com");
    CHECK(originFromUrl("http://10.1.2.3:8000/login") == "http://10.1.2.3:8000");
    CHECK(originFromUrl("https://nytimes.com@evil.com/") == "https://evil.com");
    CHECK(originFromUrl("https://evil.com?https://nytimes.com/") == "https://evil.com");
    CHECK(originFromUrl("https://a.com") != originFromUrl("http://a.com"));
    CHECK(originFromUrl("file:///etc/passwd").empty()); CHECK(originFromUrl("about:blank").empty());

    {   Vault v(fast); v.setDir(dir);
        CHECK(!v.exists() && !v.unlocked());
        CHECK(!v.put("https://a.com", "u", "p"));                 // nothing is ever saved without a PIN
        CHECK(!v.exists());
        CHECK(!v.create("12345"));                                // too short
        CHECK(v.create("correct horse"));
        CHECK(v.put("https://a.com", "ann", "s3cret\t\n\xC3\xA9 ")); // tabs, newlines and UTF-8 survive
        CHECK(v.put("https://b.com", "bob", "hunter2"));
        CHECK(v.put("https://b.com", "", "hunter3"));             // password-only page keeps the name
        CHECK(!v.put("", "x", "y")); CHECK(!v.put("https://c.com", "x", ""));
        CHECK(!v.create("another pin"));                          // never replaces an existing vault
        CHECK(v.size() == 2);
        v.lock(); CHECK(!v.unlocked() && !v.find("https://a.com")); CHECK(!v.put("https://d.com", "u", "p"));
    }
    struct stat st; CHECK(stat(file.c_str(), &st) == 0 && (st.st_mode & 0777) == 0600);
    const std::string raw = slurpFile(file);
    for (const char* leak : { "s3cret", "hunter", "ann", "a.com", "correct horse" }) CHECK(raw.find(leak) == std::string::npos);

    {   Vault v(fast); v.setDir(dir);
        CHECK(v.open("wrong pin") == Open::WrongPin); CHECK(!v.unlocked() && v.size() == 0); CHECK(v.triesLeft() == 4);
        CHECK(v.open("correct horse") == Open::Ok); CHECK(v.triesLeft() == 5);
        CHECK(v.find("https://a.com")->pass == "s3cret\t\n\xC3\xA9 "); CHECK(v.find("https://a.com")->user == "ann");
        CHECK(v.find("https://b.com")->user == "bob" && v.find("https://b.com")->pass == "hunter3");
        CHECK(!v.find("http://a.com")); CHECK(!v.find("https://sub.a.com")); CHECK(!v.find(""));
        CHECK(v.put("https://a.com", "ann", "new"));
    }
    CHECK(slurpFile(file).substr(24, 12) != raw.substr(24, 12));  // every write uses a fresh IV

    // Any changed byte is refused: header, salt, IV, tag, body.
    const std::string good = slurpFile(file);
    for (size_t at : { size_t(7), size_t(9), size_t(25), size_t(40), good.size() - 1 }) {
        std::string bad = good; bad[at] = char(bad[at] ^ 1); spit(file, bad);
        Vault v(fast); v.setDir(dir); CHECK(v.open("correct horse") != Open::Ok); CHECK(!v.unlocked());
        std::remove((dir + "/vault-tries.txt").c_str());
    }
    for (size_t len : { size_t(0), size_t(10), size_t(51) }) {
        spit(file, good.substr(0, len));
        Vault v(fast); v.setDir(dir); CHECK(v.open("correct horse") == Open::Error);
    }
    {   std::string huge = good; huge[5] = 30; spit(file, huge);   // 2^30 would need a terabyte
        Vault v(fast); v.setDir(dir); CHECK(v.open("correct horse") == Open::Error); }
    std::remove((dir + "/vault-tries.txt").c_str());
    spit(file, good);

    // Wrong PINs: 5 at once, then a growing wait that survives a restart and that the right PIN obeys too.
    long now = 1000, wait = 0;
    for (int i = 0; i < 5; ++i) { Vault v(fast); v.setDir(dir); CHECK(v.open("nope nope", now) == Open::WrongPin); }
    {   Vault v(fast); v.setDir(dir);
        CHECK(v.open("correct horse", now + 1, &wait) == Open::Wait); CHECK(wait == 59);
        CHECK(v.open("nope nope", now + 60) == Open::WrongPin);
        CHECK(v.open("correct horse", now + 61, &wait) == Open::Wait); CHECK(wait == 119);
        CHECK(v.open("correct horse", now + 180) == Open::Ok);     // success clears the count
        CHECK(v.triesLeft() == 5);
        CHECK(v.destroy()); CHECK(!v.exists() && !v.unlocked());
    }
    {   Vault v; v.setDir(dir);                                    // the real scrypt cost works (128 MB)
        CHECK(v.create("123456", {{ "https://old.com", "u", "p" }})); v.lock();
        CHECK(v.open("123456") == Open::Ok && v.find("https://old.com")); CHECK(v.destroy()); }
    rmdir(dir.c_str());
    std::puts("vault_test: OK"); return 0;
}
