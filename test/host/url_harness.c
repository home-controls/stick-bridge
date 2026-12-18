// Checks the firmware's own url_core.c (test_url.py builds it with ASan/UBSan).
//
//   url_harness selftest

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "url_core.h"

static int fails, checks;

// Resolves ref against base, both into a separate buffer and in place (out == base, as the redirect loop does).
static void expect(const char *base, const char *ref, const char *want) {
    char out[2048], inplace[2048];
    checks++;
    memset(out, 'X', sizeof(out));
    out[sizeof(out) - 1] = 0;
    bool ok = url_resolve(base, ref, out, sizeof(out));
    if (want ? !ok || strcmp(out, want) != 0 : ok || out[0] != 'X') {
        printf("FAIL url_resolve(\"%s\", \"%s\") = %s \"%s\", want %s\n", base, ref, ok ? "true" : "false", ok ? out : "",
               want ? want : "false (out unchanged)");
        fails++;
    }
    checks++;
    strcpy(inplace, base);
    ok = url_resolve(inplace, ref, inplace, sizeof(inplace));
    if (want ? !ok || strcmp(inplace, want) != 0 : ok || strcmp(inplace, base) != 0) {
        printf("FAIL in place: url_resolve(\"%s\", \"%s\") = \"%s\"\n", base, ref, inplace);
        fails++;
    }
}

static void scheme(const char *s, url_scheme_t want) {
    checks++;
    if (url_scheme(s) != want) {
        printf("FAIL url_scheme(\"%s\") = %d, want %d\n", s ? s : "(null)", url_scheme(s), want);
        fails++;
    }
}

// Every cap from 0 to the result's size: false below strlen + 1, exact at it, never a byte written past cap.
static void caps(const char *base, const char *ref, const char *want) {
    size_t need = strlen(want) + 1;
    for (size_t cap = 0; cap <= need + 2; cap++) {
        checks++;
        char *out = malloc(cap ? cap : 1);  // exactly cap bytes: ASan catches a write past them
        if (cap) memset(out, 'X', cap);
        bool ok = url_resolve(base, ref, out, cap);
        bool good = cap >= need ? ok && strcmp(out, want) == 0 : !ok && (cap == 0 || out[0] == 'X');
        if (!good) {
            printf("FAIL cap %zu: url_resolve(\"%s\", \"%s\") = %s\n", cap, base, ref, ok ? out : "false");
            fails++;
        }
        free(out);
    }
}

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;
    scheme("https://a/", URL_HTTPS);
    scheme("HTTPS://a/", URL_HTTPS);
    scheme("HtTpS://a/", URL_HTTPS);
    scheme("http://a/", URL_HTTP);
    scheme("HTTP://a/", URL_HTTP);
    scheme("https:/a", URL_OTHER);
    scheme("https", URL_OTHER);
    scheme("ftp://a/", URL_OTHER);
    scheme("//a/b", URL_OTHER);
    scheme("/a", URL_OTHER);
    scheme("", URL_OTHER);
    scheme(NULL, URL_OTHER);

    const char *B = "https://github.com/home-controls/stick-bridge/releases/latest/download/manifest.json";
    // absolute: as is, scheme in lower case, query kept
    expect(B, "https://objects.example.com/a/b?sig=x%2By&exp=1", "https://objects.example.com/a/b?sig=x%2By&exp=1");
    expect(B, "HTTPS://Objects.Example.com/A?Q=1", "https://Objects.Example.com/A?Q=1");
    expect(B, "Http://example.com/x", "http://example.com/x");  // the callers refuse http after this
    expect(B, "http://example.com", "http://example.com");
    // scheme-relative: base's scheme
    expect(B, "//release-assets.example.com/a?x=1", "https://release-assets.example.com/a?x=1");
    expect("http://192.168.1.20:8070/m.json", "//192.168.1.20:8071/x", "http://192.168.1.20:8071/x");
    // host-relative: base's scheme, host and port
    expect(B, "/home-controls/stick-bridge/releases/download/v2.3.3/manifest.json",
           "https://github.com/home-controls/stick-bridge/releases/download/v2.3.3/manifest.json");
    expect("https://h:8443/a/b?q=1#f", "/c?d=2", "https://h:8443/c?d=2");
    expect("https://h", "/c", "https://h/c");
    expect("https://h?q", "/c", "https://h/c");
    expect("HTTPS://h/a", "/c", "HTTPS://h/c");  // base's own spelling is kept
    // query only: base without its query or fragment
    expect("https://h/a/b?old=1", "?new=2", "https://h/a/b?new=2");
    expect("https://h/a/b#f", "?new=2", "https://h/a/b?new=2");
    expect("https://h", "?q", "https://h?q");
    // relative to base's directory (the manifest's "file")
    expect(B, "stick-bridge-2.3.3.bin", "https://github.com/home-controls/stick-bridge/releases/latest/download/stick-bridge-2.3.3.bin");
    expect("https://h/dir/m.json?x=/y/z", "f.bin", "https://h/dir/f.bin");
    expect("https://h/dir/", "f.bin", "https://h/dir/f.bin");
    expect("https://h/m.json", "sub/f.bin", "https://h/sub/f.bin");
    expect("https://h", "f.bin", "https://h/f.bin");
    expect("https://h?x=/y", "f.bin", "https://h/f.bin");
    expect("https://h/a/b", "../c", "https://h/a/../c");  // dot segments go to the server as they are
    expect("https://h/a/b", "c:d/e", NULL);  // "c:" is a scheme
    expect("https://h/a/b", "./c:d", "https://h/a/./c:d");
    // refused
    expect(B, "", NULL);
    expect(B, "#frag", NULL);
    expect(B, "ftp://example.com/x", NULL);
    expect(B, "javascript:alert(1)", NULL);
    expect(B, "https:/one-slash", NULL);
    expect(B, "/a b", NULL);
    expect(B, "/a\r\nX-Evil: 1", NULL);
    expect(B, "/a\tb", NULL);
    expect(B, "/a\x7f", NULL);
    expect("/relative/base", "x", NULL);
    expect("ftp://h/a", "/x", NULL);
    expect("", "/x", NULL);

    // cap: false (out untouched) until the result fits with its terminator, never a byte past cap
    caps(B, "https://example.com/abc", "https://example.com/abc");
    caps(B, "HTTPS://example.com/abc", "https://example.com/abc");
    caps("https://h/a/b", "//x/y", "https://x/y");
    caps("https://h/a/b", "/y", "https://h/y");
    caps("https://h/a/b", "?y", "https://h/a/b?y");
    caps("https://h/a/b", "y", "https://h/a/y");
    caps("https://h", "y", "https://h/y");

    // GitHub's last hop: a signed address of ~900 characters fits 2048 bytes; one that would need 2049 doesn't
    char loc[2100], out[2048];
    strcpy(loc, "https://release-assets.githubusercontent.com/github-production-release-asset/1/2?sig=");
    size_t n = strlen(loc);
    memset(loc + n, 'a', 2047 - n);
    loc[2047] = 0;
    checks++;
    if (!url_resolve(B, loc, out, sizeof(out)) || strcmp(out, loc) != 0) {
        printf("FAIL a 2047-character Location doesn't fit 2048 bytes\n");
        fails++;
    }
    loc[2047] = 'a';
    loc[2048] = 0;
    checks++;
    if (url_resolve(B, loc, out, sizeof(out))) {
        printf("FAIL a 2048-character Location fits 2048 bytes\n");
        fails++;
    }

    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
