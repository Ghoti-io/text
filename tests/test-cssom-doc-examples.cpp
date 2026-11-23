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
 * The code in the CSS CSSOM manual (documentation/formats/css-cssom.md), compiled and run.
 *
 * Every ```c block in the manual is a file in tests/doc-snippets/css/, and this test holds the two together
 * in both directions: each file is compiled here (as C++, so each is written in the common subset of the two
 * languages), run, and its output compared with what the manual says it prints; and the manual is read, and
 * each of its ```c blocks must be one of the files, byte for byte, with none left over, and the block after
 * each must be the output this test expects.
 */

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <ghoti.io/text/css.h>
#include <stdio.h>
#include <string.h>

namespace snippets {
#include "doc-snippets/css/cssom-computed.c"
#include "doc-snippets/css/cssom-declaration.c"
#include "doc-snippets/css/cssom-inline-style.c"
#include "doc-snippets/css/cssom-sheet.c"
#include "doc-snippets/css/cssom-insert.c"
#include "doc-snippets/css/cssom-setters.c"
#include "doc-snippets/css/cssom-snapshot.c"
#include "doc-snippets/css/cssom-document.c"
#include "doc-snippets/css/cssom-events.c"
#include "doc-snippets/css/cssom-markup.c"
} // namespace snippets

namespace {

struct Snippet {
  const char * file;
  void (*run)();
  const char * output;
};

const Snippet kSnippets[] = {
    {"cssom-computed.c", snippets::cssom_computed,
        "color: rgb(255, 0, 0) (computed)\nborder-top-color: rgb(255, 0, 0) (used)\nwidth: 49.5px (used)\nmargin-top: 0px (computed)\ncolor: rgb(0, 0, 255) (computed)\ncssText: \"\"\nsetProperty: NoModificationAllowedError\n"},
    {"cssom-declaration.c", snippets::cssom_declaration,
        "margin-top: 5px -> changed\nmargin: 1px 2px -> changed\nmargin: 1px 2px -> unchanged\ncolor: nonsense -> ignored: invalid value\ncolor: red -> changed\n"
        "width: 1px -> ignored: bad priority\nbogus: 1 -> ignored: unknown property\ncssText: margin: 1px 2px; color: red !important;\nremoved margin: 1px 2px\nlength: 1\n"},
    {"cssom-inline-style.c", snippets::cssom_inline_style, "attribute: color: blue; margin: 1px; (written: yes)\nagain: written: no\nwidth: 5px\ncolor: \"\"\n"},
    {"cssom-insert.c", snippets::cssom_insert, "insert media: success\n@import url(a.css); -> HierarchyRequestError\nt|c { } -> SyntaxError\na { } b { } -> SyntaxError\nd { } -> IndexSizeError\ndeleted: @media print {\n  s|b { width: 1px; }\n} (parentStyleSheet is null)\n@namespace s url(\"urn:s\");\na {\n  color: red;\n  & > c { }\n  width: 2px;\n}\n"},
    {"cssom-setters.c", snippets::cssom_setters, "selectorText: changed 1\nselectorText: ignored 1\ncssText: d > e { color: red; }\ndeleteMedium: NotFoundError\nmediaText: print, not all, tv\nsystem: ignored 1\ncounter style: @counter-style n { system: cyclic; symbols: x y z; }\npage block: 5 declarations, transform ignored 1\npage: @page { margin: 1em 2em; size: landscape; }\nold rule: parentStyleSheet is null; sheet rules: 1\nreplaceSync on a parsed sheet: NotAllowedError\n"},
    {"cssom-snapshot.c", snippets::cssom_snapshot,
        "records: 2, imports: 0\nafter the import: records 2, imports 1, imported records 1\nasked again: the same object\nafter a change in the import: a new object, imported records 2; the second still has 1\n"},
    {"cssom-document.c", snippets::cssom_document,
        "index: 1 records, asked again: the same object\nafter adopting: 2 records in 2 sheets (the old index is not the new one: yes)\nchange: matches yes\nafter the resize: 3 records, the sheet is the same object\n"},
    {"cssom-events.c", snippets::cssom_events, "rule inserted at 0, selectors ul > li.on[title] (class yes, attribute yes), detached no\nrule replaced at 0, was ul > li.on[title], selectors p, q (class no, attribute no), detached no\nin the batch: nothing yet\nrule removed at 0, selectors p, q (class no, attribute no), detached yes\ndeclarations changed at 0, selectors a (class no, attribute no), 1 properties, detached no\n"},
    {"cssom-markup.c", snippets::cssom_markup, "sheets: 2 (the style with type text/plain has none)\nsync of an unchanged tree: walks 0\nafter the text change: a new sheet, the old sheet has no owner, outcome changed\n"},
    {"cssom-sheet.c", snippets::cssom_sheet, "rules: 2, dropped: 1\nCSSStyleRule (type 1) at line 1\nCSSMediaRule (type 4) at line 2\nstyle: width: 2px; (sheet version 1, owner is the sheet: yes)\nafter the release: 2 rules\n"},
};

std::string slurp(const std::string & path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

std::string find_file(const std::string & relative_to_tests) {
  std::vector<std::string> roots;
  const std::string here = __FILE__;
  const size_t slash = here.rfind('/');
  roots.push_back(slash == std::string::npos ? "." : here.substr(0, slash));
  roots.push_back("tests");
  roots.push_back("../..");
  for (const std::string & r : roots) {
    const std::string path = r + "/" + relative_to_tests;
    std::ifstream in(path, std::ios::binary);
    if (in) {
      return path;
    }
  }
  return "";
}

TEST(CssomDocExamples, EveryFencedCBlockIsASnippetAndItsOutputIsTheBlockAfterIt) {
  const std::string manual_path = find_file("../documentation/formats/css-cssom.md");
  ASSERT_NE(manual_path, "") << "documentation/formats/css-cssom.md is not where the tests can find it";
  const std::string manual = slurp(manual_path);
  struct Block {
    std::string code;
    std::string output;
  };
  std::vector<Block> blocks;
  size_t at = 0;
  for (;;) {
    const size_t open = manual.find("\n```c\n", at);
    if (open == std::string::npos) {
      break;
    }
    const size_t body = open + 6;
    const size_t close = manual.find("\n```\n", body - 1);
    ASSERT_NE(close, std::string::npos) << "a ```c block is never closed";
    Block b;
    b.code = manual.substr(body, close + 1 - body);
    // The output: the next plain ``` block, after "prints".
    const size_t out_open = manual.find("\n```\n", close + 4);
    const size_t prints = manual.find("prints", close);
    if (out_open != std::string::npos && prints != std::string::npos && prints < out_open) {
      const size_t out_body = out_open + 5;
      const size_t out_close = manual.find("\n```\n", out_body - 1);
      if (out_close != std::string::npos) {
        b.output = manual.substr(out_body, out_close + 1 - out_body);
      }
    }
    blocks.push_back(b);
    at = close + 4;
  }
  EXPECT_EQ(manual.find("```cpp"), std::string::npos);
  EXPECT_EQ(blocks.size(), sizeof(kSnippets) / sizeof(kSnippets[0])) << "every ```c block is a snippet that is compiled and run";
  for (const Snippet & s : kSnippets) {
    const std::string path = find_file(std::string("doc-snippets/css/") + s.file);
    ASSERT_NE(path, "") << s.file;
    const std::string source = slurp(path);
    bool found = false;
    for (const Block & b : blocks) {
      if (b.code == source) {
        found = true;
        EXPECT_EQ(b.output, s.output) << s.file << ": the manual says it prints something else";
      }
    }
    EXPECT_TRUE(found) << s.file << " is not in the manual, byte for byte";
  }
}

TEST(CssomDocExamples, EverySnippetRunsAndPrintsWhatTheManualSays) {
  for (const Snippet & s : kSnippets) {
    SCOPED_TRACE(s.file);
    testing::internal::CaptureStdout();
    s.run();
    const std::string out = testing::internal::GetCapturedStdout();
    EXPECT_EQ(out, s.output);
  }
}

} // namespace
