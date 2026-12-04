// The identities the OTA self-test accepts from the scope (docs/bridge-ota.md): stock "OWON,HDS25S,<serial>,V8.8.0", the open
// firmware "FreeHDS,HDS25S,<serial>,<version>" (named OpenScopemeter until 2026-12-01, OpenHDS until 2026-12-04: units
// not yet updated still say so); its loader answers the same with "loader V<n> slot <A|B>" as version. Hardware-free:
// tests/test_bridge_idn.py compiles it.
#pragma once
#include <stdbool.h>
#include <string.h>

static inline bool idn_ok(const char *s) {
  return strstr(s, "OWON,HDS") || strstr(s, "FreeHDS,HDS") || strstr(s, "OpenHDS,HDS") || strstr(s, "OpenScopemeter,HDS");
}
