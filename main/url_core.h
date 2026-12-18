#pragma once
// Address resolution for redirects (updater.c, fwcat.c) and the update manifest's "file" (updater.c), with no
// ESP-IDF in it (test/host/test_url.py checks it on the host).

#include <stdbool.h>
#include <stddef.h>

typedef enum { URL_OTHER = 0, URL_HTTP, URL_HTTPS } url_scheme_t;

// "https://..." or "http://..." in any case; URL_OTHER for anything else (a relative reference included).
url_scheme_t url_scheme(const char *s);

// Resolves ref against base (an absolute http or https address) into out, which may be base itself:
//   "https://host/p"   as is, the scheme written in lower case ("HTTPS://" is https)
//   "//host/p"         on base's scheme
//   "/p"               on base's scheme and host
//   "?q"               base without its query
//   "name", "dir/name" in base's directory
// Dot segments ("../") are passed on as they are. false, with out unchanged, when base isn't an absolute http(s)
// address, ref is empty, starts with '#', has another scheme ("ftp:", "javascript:") or holds a space or a control
// character, or the result doesn't fit in cap bytes.
bool url_resolve(const char *base, const char *ref, char *out, size_t cap);
