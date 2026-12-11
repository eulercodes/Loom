#pragma once

// The resources (embedded Python scripts, icons, examples) live in the static library loom_core.
// A linker may drop an unreferenced resource object from a static library, so every entry point
// (the app, the tests, Introspector) calls this once. It is safe to call repeatedly.
void loomInitResources();
