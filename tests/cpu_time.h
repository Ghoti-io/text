/*
 * SPDX-License-Identifier: LGPL-3.0-only
 *
 * Copyright (C) 2026 Corey Pennycuff
 *
 * This file is part of Ghoti.io Text.
 *
 * Ghoti.io Text is free software: you can redistribute it and/or modify it
 * under the terms of the GNU Lesser General Public License version 3 as
 * published by the Free Software Foundation.
 *
 * Ghoti.io Text is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY
 * or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU Lesser General Public
 * License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/**
 * @file
 *
 * The processor time a test has used, for the tests that bound how much work
 * something takes.
 *
 * A seed replay or a scaling test that reads a wall clock is held to the
 * host as much as to the library: on a loaded host the process waits for a
 * processor, the wait is counted, and a run that did no more work than usual
 * fails. The hazard these bounds stand guard over is work that grows faster
 * than its input - a rescan on every feed, a quadratic walk - and that shows in
 * the processor time the process spent, which a wait does not add to. So the
 * bound is on that: user and system time, of every thread of the process.
 *
 * A wait that is the point of a test (a thread that must be seen within a
 * time) is a wall-clock question and keeps its clock.
 */

#ifndef GHOTI_IO_GTEXT_TESTS_CPU_TIME_H
#define GHOTI_IO_GTEXT_TESTS_CPU_TIME_H

#include <cstdio>
#include <cstdlib>

#if defined(_WIN32)
/* without these, windows.h defines min and max as macros, and every std::min in a test that includes this is a syntax error */
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <time.h>
#endif

namespace test_cpu {

/// Processor seconds this process has used so far. Only a difference of two readings means anything. A host on which the clock cannot be
/// read stops the test rather than reading zero, which would pass every bound.
inline double seconds() {
#if defined(_WIN32)
  FILETIME created, exited, kernel, user;
  if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) {
    std::fprintf(stderr, "cpu_time.h: GetProcessTimes failed\n");
    std::abort();
  }
  ULARGE_INTEGER k, u;
  k.LowPart = kernel.dwLowDateTime;
  k.HighPart = kernel.dwHighDateTime;
  u.LowPart = user.dwLowDateTime;
  u.HighPart = user.dwHighDateTime;
  return static_cast<double>(k.QuadPart + u.QuadPart) / 1e7;   // 100 ns units
#else
  struct timespec ts;
  if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts) != 0) {
    std::fprintf(stderr, "cpu_time.h: clock_gettime(CLOCK_PROCESS_CPUTIME_ID) failed\n");
    std::abort();
  }
  return static_cast<double>(ts.tv_sec) + static_cast<double>(ts.tv_nsec) / 1e9;
#endif
}

}  // namespace test_cpu

#endif  // GHOTI_IO_GTEXT_TESTS_CPU_TIME_H
