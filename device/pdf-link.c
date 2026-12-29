// pdf-link: print the web address of the PDF link at a point of a reMarkable document page, if there is one.
//
//   pdf-link <document id> <page id> <x> <y>     x, y: 0..1 from the left / top edge of the PDF page
//
// xochitl itself leaves web links out when it reads a page (it asks its renderer for page links only), so
// device/xochitl/rmweb-links.qmd asks this tool instead. Uses the tablet's own libpdfium. Reads files only.
#include <ctype.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

typedef struct { float left, top, right, bottom; } FsRect;

static char *slurp(const char *path) {
  FILE *f = fopen(path, "rb");
  if (!f) return NULL;
  size_t cap = 1 << 16, n = 0, r;
  char *b = malloc(cap);
  while (b && (r = fread(b + n, 1, cap - n - 1, f)) > 0) {
    n += r;
    if (cap - n < 2) { char *g = realloc(b, cap *= 2); if (!g) { free(b); b = NULL; break; } b = g; }
  }
  fclose(f);
  if (b) b[n] = 0;
  return b;
}

static int isId(const char *s) {   // a UUID: nothing else may become part of a path
  size_t n = strlen(s);
  if (n != 36) return 0;
  for (size_t i = 0; i < n; i++)
    if (!(isxdigit((unsigned char)s[i]) || s[i] == '-')) return 0;
  return 1;
}

// Page number inside the PDF: "redir" of the page in <id>.content. -1 for a page added on the tablet.
static int pdfPage(const char *content, const char *pageId) {
  const char *p = strstr(content, pageId);
  while (p) {   // the id also appears under "lastOpened": take the one written as "id": "..."
    const char *q = p - 1;
    if (q > content && *q == '"') {
      q--;
      while (q > content && isspace((unsigned char)*q)) q--;
      if (*q == ':') {
        q--;
        while (q > content && isspace((unsigned char)*q)) q--;
        if (q - content >= 3 && !strncmp(q - 3, "\"id\"", 4)) break;
      }
    }
    p = strstr(p + 1, pageId);
  }
  if (!p) return -1;
  const char *end = strstr(p, "\"id\""), *r = strstr(p, "\"redir\"");
  if (!r || (end && r > end)) return -1;
  const char *v = strstr(r, "\"value\""), *close = strchr(r, '}');
  if (!v || !close || v > close) return -1;
  v += 7;
  while (*v == ':' || isspace((unsigned char)*v)) v++;
  return isdigit((unsigned char)*v) ? atoi(v) : -1;
}

int main(int argc, char **argv) {
  if (argc != 5 || !isId(argv[1]) || !isId(argv[2])) return 2;
  const double fx = atof(argv[3]), fy = atof(argv[4]);
  if (!(fx >= 0 && fx <= 1 && fy >= 0 && fy <= 1)) return 0;
  const char *root = getenv("PDF_LINK_ROOT");   // tests only
  char path[512];
  snprintf(path, sizeof path, "%s/%s.content", root ? root : "/home/root/.local/share/remarkable/xochitl", argv[1]);
  char *content = slurp(path);
  if (!content) return 1;
  const int page = pdfPage(content, argv[2]);
  if (page < 0) return 0;
  strcpy(strrchr(path, '.'), ".pdf");

  void *so = dlopen("libpdfium.so", RTLD_NOW);
  if (!so) { fprintf(stderr, "%s\n", dlerror()); return 1; }
#define FN(ret, name, ...) ret (*name)(__VA_ARGS__) = (ret (*)(__VA_ARGS__))dlsym(so, #name); if (!name) return 1
  FN(void, FPDF_InitLibraryWithConfig, const void *);
  FN(void *, FPDF_LoadDocument, const char *, const char *);
  FN(void *, FPDF_LoadPage, void *, int);
  FN(float, FPDF_GetPageWidthF, void *);
  FN(float, FPDF_GetPageHeightF, void *);
  FN(int, FPDF_PageToDevice, void *, int, int, int, int, int, double, double, int *, int *);
  FN(int, FPDFLink_Enumerate, void *, int *, void **);
  FN(int, FPDFLink_GetAnnotRect, void *, FsRect *);
  FN(void *, FPDFLink_GetAction, void *);
  FN(unsigned long, FPDFAction_GetType, void *);
  FN(unsigned long, FPDFAction_GetURIPath, void *, void *, void *, unsigned long);
  struct { int version; const char **fonts; void *isolate; unsigned slot; } config = {2, NULL, NULL, 0};
  FPDF_InitLibraryWithConfig(&config);
  void *doc = FPDF_LoadDocument(path, NULL);
  void *pg = doc ? FPDF_LoadPage(doc, page) : NULL;
  if (!pg) return 1;

  // Compare in a 1/20 pt grid that starts at the top left, so that crop boxes and rotation are pdfium's job.
  const int W = (int)(FPDF_GetPageWidthF(pg) * 20), H = (int)(FPDF_GetPageHeightF(pg) * 20);
  const double x = fx * W, y = fy * H, slack = 60;   // 3 pt around a link still count
  double best = slack + 1;
  char url[2048] = "";
  int pos = 0;
  void *link = NULL;
  while (FPDFLink_Enumerate(pg, &pos, &link)) {
    void *action = FPDFLink_GetAction(link);
    FsRect r;
    char u[2048];
    if (!action || FPDFAction_GetType(action) != 3 || !FPDFLink_GetAnnotRect(link, &r)) continue;
    const unsigned long n = FPDFAction_GetURIPath(doc, action, u, sizeof u);
    if (n < 2 || n > sizeof u) continue;
    int ok = !strncasecmp(u, "http://", 7) || !strncasecmp(u, "https://", 8);
    for (const char *c = u; *c && ok; c++) ok = *c > 32 && *c < 127;
    int x1, y1, x2, y2;
    if (!ok || !FPDF_PageToDevice(pg, 0, 0, W, H, 0, r.left, r.top, &x1, &y1) ||
        !FPDF_PageToDevice(pg, 0, 0, W, H, 0, r.right, r.bottom, &x2, &y2)) continue;
    if (x1 > x2) { int t = x1; x1 = x2; x2 = t; }
    if (y1 > y2) { int t = y1; y1 = y2; y2 = t; }
    const double dx = x < x1 ? x1 - x : x > x2 ? x - x2 : 0, dy = y < y1 ? y1 - y : y > y2 ? y - y2 : 0;
    const double d = dx > dy ? dx : dy;   // the nearest link wins
    if (d <= slack && d < best) { best = d; strcpy(url, u); }
  }
  if (*url) puts(url);
  return 0;
}
