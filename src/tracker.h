// tracker.h - allocation tracker interface (Section 5.12).
#pragma once

// Marks the start of the program's own allocations.
void trackerBegin();
// Number of allocations made since trackerBegin() that are still live.
unsigned long long trackerLive();
// Prints "allocations: X made, Y freed, Z live" (and LEAK: ...). Returns
// non-zero when allocations are still live.
int trackerReport();
