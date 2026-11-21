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
 * Ghoti.io Text is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE.  See the GNU Lesser General Public License
 * for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/**
 * @file
 *
 * Every tracked seed of the computed-style fuzzer, run through the fuzzer's own
 * properties.
 *
 * tests/fuzz/fuzz_css_style.cpp is a libFuzzer harness and needs clang; the
 * properties it checks - a style computed twice is the same, a computed value is a fixed point, the counters keep their
 * bounds, the block API and the cascade agree, a failed allocation is OOM and leaks nothing - do not. This test includes the harness as it is and calls
 * its entry point on every file in tests/fuzz/corpus/css-style, so `make
 * test` (and test-asan, and test-tsan) replays the corpus with no fuzzer
 * built. A reproducer the fuzzer finds is kept there as `reproducer-*.seed`
 * and is replayed here on every run.
 *
 * A harness aborts when a property fails; the handler names the file first.
 */

#include <algorithm>
#include <chrono>
#include <ctime>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "css_test_support.h"
#include "markup_test_support.h"

#define LLVMFuzzerTestOneInput css_style_entry
#include "fuzz/fuzz_css_style.cpp"
#undef LLVMFuzzerTestOneInput

namespace {

char g_current[512];

void name_the_input(int) {
  std::fprintf(stderr, "\ntest-css-style-fuzz-seeds: the input being replayed was %s\n", g_current);
  std::fflush(stderr);
  std::signal(SIGABRT, SIG_DFL);
  std::raise(SIGABRT);
}

namespace fs = std::filesystem;

std::vector<std::string> seeds(const std::string & directory) {
  std::vector<std::string> out;
  std::error_code ec;
  for (const auto & entry : fs::directory_iterator(directory, ec)) {
    const std::string name = entry.path().filename().string();
    if (name.size() > 5 && name.compare(name.size() - 5, 5, ".seed") == 0) {
      out.push_back(entry.path().generic_string());
    }
  }
  std::sort(out.begin(), out.end());
  return out;
}

std::string slurp(const std::string & path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

std::string corpus_dir() {
  std::vector<std::string> candidates;
  if (const char * env = std::getenv("GTEXT_FUZZ_CORPUS")) {
    candidates.push_back(env);
  }
  candidates.push_back((fs::path(__FILE__).parent_path() / "fuzz" / "corpus").generic_string());
  candidates.push_back("tests/fuzz/corpus");
  candidates.push_back("../tests/fuzz/corpus");
  candidates.push_back("../../tests/fuzz/corpus");
  for (const std::string & c : candidates) {
    std::error_code ec;
    if (fs::is_directory(fs::path(c) / "css-style", ec)) {
      return c;
    }
  }
  return "tests/fuzz/corpus";
}

class CssStyleFuzzSeeds : public ::testing::Test {
 protected:
  void SetUp() override {
    std::signal(SIGABRT, name_the_input);
  }
  void TearDown() override {
    std::signal(SIGABRT, SIG_DFL);
  }
};

TEST_F(CssStyleFuzzSeeds, EverySeedHoldsEveryProperty) {
  const std::string dir = corpus_dir() + "/css-style";
  const auto files = seeds(dir);
  // The floor: tools/css/make-fuzz-style-seeds.py writes about 940: every scenario with each combination of sources and spellings, with small limits, as an HTML element, with an environment and with an allocation failed.
  constexpr size_t kMinSeeds = 900;
  ASSERT_GE(files.size(), kMinSeeds) << "the seed corpus is missing from " << dir << "; tools/css/make-fuzz-style-seeds.py writes it";
  /* the bound is on the work the replay does, in CPU time of this process: a run beside other jobs (a sanitizer build under load took 67 s of wall time for 31 s of work) is not a slower library */
  const std::clock_t start = std::clock();
  for (const std::string & path : files) {
    std::snprintf(g_current, sizeof g_current, "%s", path.c_str());
    const std::string data = slurp(path);
    css_style_entry(reinterpret_cast<const uint8_t *>(data.data()), data.size());
  }
  const double seconds = static_cast<double>(std::clock() - start) / CLOCKS_PER_SEC;
  RecordProperty("replay_seconds", std::to_string(seconds));
  EXPECT_LT(seconds, 60.0 * css_test::slowdown()) << files.size() << " seeds took " << seconds << " s";
}

} // namespace
