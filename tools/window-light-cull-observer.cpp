// Retired after the 2026-11-15 detach-time EXCEPTION_SINGLE_STEP crash.
// Use THIEF_LIGHTING_AUDIT_WINDOW with the internal bounded audit instead.
// Intentionally cannot attach to any process.
#include <cstdio>
int main(){std::fputs("External breakpoint observer retired; use the internal window-light audit.\n",stderr);return 2;}
