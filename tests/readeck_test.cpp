// Host test for readeck.h (server address, suggestion, stored connection).
#include "../engine/wpeqt/readeck.h"
#include <cstdio>
using namespace rmweb;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); return 1; } } while (0)

int main() {
    CHECK(readeckServer("10.1.2.3:8000") == "http://10.1.2.3:8000");
    CHECK(readeckServer(" read.example.org/ ") == "https://read.example.org");
    CHECK(readeckServer("read.example.org:8443/readeck/") == "https://read.example.org:8443/readeck");
    CHECK(readeckServer("http://read.example.org/login?r=/") == "http://read.example.org/login");
    CHECK(readeckServer("localhost:8000") == "http://localhost:8000");
    CHECK(readeckServer("").empty()); CHECK(readeckServer("  ").empty());
    CHECK(readeckServer("file:///etc/passwd").empty()); CHECK(readeckServer("https://").empty());

    std::vector<HistoryEntry> h(3);
    h[0].url = "https://readeck.org/en/"; h[0].title = "Readeck";
    h[1].url = "https://example.org/x"; h[1].title = "News";
    CHECK(suggestReadeck(h).empty());
    h[2].url = "http://10.1.2.3:8000/bookmarks/unread"; h[2].title = "Unread - Readeck";
    CHECK(suggestReadeck(h) == "http://10.1.2.3:8000");

    char tmpl[] = "/tmp/rmweb-readeck-XXXXXX"; const std::string dir = mkdtemp(tmpl);
    CHECK(!loadReadeck(dir).connected());
    CHECK(saveReadeck(dir, { "http://10.1.2.3:8000", "tok" }));
    struct stat st; CHECK(stat((dir + "/readeck.txt").c_str(), &st) == 0 && (st.st_mode & 0777) == 0600);
    const Readeck r = loadReadeck(dir); CHECK(r.connected() && r.server == "http://10.1.2.3:8000" && r.token == "tok");
    CHECK(eraseReadeck(dir) && eraseReadeck(dir) && !loadReadeck(dir).connected());
    std::printf("readeck_test: OK\n");
}
