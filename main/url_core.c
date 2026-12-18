#include "url_core.h"

#include <string.h>
#include <strings.h>

static bool alpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

url_scheme_t url_scheme(const char *s) {
    if (!s) return URL_OTHER;
    if (strncasecmp(s, "https://", 8) == 0) return URL_HTTPS;
    if (strncasecmp(s, "http://", 7) == 0) return URL_HTTP;
    return URL_OTHER;
}

// Length of a scheme at the start of s ("name:" per RFC 3986), 0 when there is none.
static size_t scheme_len(const char *s) {
    if (!alpha(s[0])) return 0;
    size_t i = 1;
    while (alpha(s[i]) || (s[i] >= '0' && s[i] <= '9') || s[i] == '+' || s[i] == '-' || s[i] == '.') i++;
    return s[i] == ':' ? i : 0;
}

bool url_resolve(const char *base, const char *ref, char *out, size_t cap) {
    if (!base || !ref || !out || !ref[0] || ref[0] == '#') return false;
    for (const char *p = ref; *p; p++)
        if ((unsigned char)*p <= 0x20 || *p == 0x7F) return false;  // would end or split the request line
    size_t rlen = strlen(ref);

    if (scheme_len(ref)) {  // absolute: http(s) only
        url_scheme_t s = url_scheme(ref);
        if (s == URL_OTHER || rlen + 1 > cap) return false;
        size_t sl = s == URL_HTTPS ? 5 : 4;
        memcpy(out, s == URL_HTTPS ? "https" : "http", sl);
        memcpy(out + sl, ref + sl, rlen - sl + 1);
        return true;
    }

    url_scheme_t bs = url_scheme(base);
    if (bs == URL_OTHER) return false;
    size_t colon = bs == URL_HTTPS ? 5 : 4;   // base[colon] == ':'
    size_t auth = colon + 3;                    // after "://"
    size_t path = auth + strcspn(base + auth, "/?#");
    size_t path_end = path + strcspn(base + path, "?#");

    size_t keep;           // bytes of base kept
    bool slash = false;    // a '/' goes between them (base has no path)
    if (ref[0] == '/' && ref[1] == '/') keep = colon + 1;
    else if (ref[0] == '/') keep = path;
    else if (ref[0] == '?') keep = path_end;
    else {
        keep = path;
        for (size_t i = path_end; i > path; i--)
            if (base[i - 1] == '/') {
                keep = i;
                break;
            }
        slash = keep == path;
    }
    if (keep + slash + rlen + 1 > cap) return false;
    memmove(out, base, keep);
    if (slash) out[keep] = '/';
    memcpy(out + keep + slash, ref, rlen + 1);
    return true;
}
