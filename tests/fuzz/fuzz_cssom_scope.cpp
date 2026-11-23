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
 * libFuzzer harness for the tree scopes of a document (src/css/cssom_scope.c, cssom_index.c, css_custom_function.c, css_atrule_set.c, css_cascade.c): a document over a tree that has a
 * shadow tree inside a shadow tree, three tree scopes, and sheets that are put in them, taken out, changed, reordered, disabled and given rules by a sequence of operations.
 *
 * The input is a flag byte (bit 0: fail one allocation, chosen by the next two bytes, in the operation the fourth byte names) and a list of operations, six bytes each: the operation, four
 * arguments and a spare. At most 40 run. The operations: make a sheet from a text of the pool and put it at the end of a scope, take one out of its scope, change the text of one (a new sheet of the new text takes its place), insert a
 * rule into one and delete a rule, disable or enable one, move one to another place of its scope, read the computed values of the probe elements.
 *
 * The texts of the pool are the ones that depend on the tree scope of the rule: `@function`, `@mixin`, `@keyframes`, `@counter-style` and `@font-face` names that two scopes define and a
 * third does not, `::part()`, `:host`, `::slotted()`, `@scope (:host)`, `sibling-index()` through a part, and layers.
 *
 * The reference is written apart from the code under test: a document **made again by the operations that took effect**, in order, with no failure and none of the live one's caches, over the
 * same tree. The properties:
 *
 *   the computed values of every probe property of every probe element through the live document equal the document made again's (the value, and the tree scope whose names it refers to,
 *     `gtext_css_computed_declaration_context()`, which is compared as "the same scope as the fresh document's" by the number of the scope);
 *   each scope lists the sheets the operations put in it, in the order they put them (the harness keeps its own account), and a failed operation leaves the scope's list as it was;
 *   with one allocation failed: the call is OOM or has the effect it has without the failure, and the next read agrees with the fresh document;
 *   nothing leaks, and nothing is read after it is freed (under a sanitizer).
 *
 * Seeds: tests/fuzz/corpus/cssom-scope, made by tools/css/make-fuzz-scope-seeds.py.
 * Build with: make fuzz-cssom-scope      Run: make fuzz-run-cssom-scope
 */

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <cstring>
#include <set>
#include <string>
#include <vector>

#include <ghoti.io/text/css.h>
#include <ghoti.io/text/markup.h>

#include "../css_synth_tree.h"

namespace cssom_scopefuzz {

[[noreturn]] void fail(const char * what, const std::string & detail, const std::string & input) {
  std::fprintf(stderr, "fuzz_cssom_scope: %s\n%s\ninput (%zu bytes): ", what, detail.c_str(), input.size());
  for (unsigned char c : input) {
    std::fprintf(stderr, "%02x", c);
  }
  std::fputc('\n', stderr);
  std::abort();
}

/// An allocator that fails the n-th attempt after it is armed and remembers what it holds.
struct Fault {
  GTEXT_Allocator alloc;
  std::set<void *> live;
  size_t calls = 0, fail_on = 0;
  bool failed = false;
  Fault() {
    alloc.ctx = this;
    alloc.malloc_fn = [](void * c, size_t n) -> void * {
      Fault * f = static_cast<Fault *>(c);
      if (f->hit()) {
        return nullptr;
      }
      void * p = std::malloc(n ? n : 1);
      if (p) {
        f->live.insert(p);
      }
      return p;
    };
    alloc.calloc_fn = [](void * c, size_t a, size_t b) -> void * {
      Fault * f = static_cast<Fault *>(c);
      if (f->hit()) {
        return nullptr;
      }
      void * p = std::calloc(a ? a : 1, b ? b : 1);
      if (p) {
        f->live.insert(p);
      }
      return p;
    };
    alloc.realloc_fn = [](void * c, void * old, size_t n) -> void * {
      Fault * f = static_cast<Fault *>(c);
      if (f->hit()) {
        return nullptr;
      }
      void * p = std::realloc(old, n ? n : 1);
      if (p) {
        if (old) {
          f->live.erase(old);
        }
        f->live.insert(p);
      }
      return p;
    };
    alloc.free_fn = [](void * c, void * p) {
      Fault * f = static_cast<Fault *>(c);
      if (p) {
        f->live.erase(p);
        std::free(p);
      }
    };
  }
  bool hit() {
    ++calls;
    if (fail_on != 0 && calls == fail_on) {
      failed = true;
      return true;
    }
    return false;
  }
  void arm(size_t n) {
    calls = 0;
    fail_on = n;
    failed = false;
  }
  void disarm() {
    fail_on = 0;
  }
};

const GTEXT_CSS_Registry * registry() {
  static GTEXT_CSS_Registry * r = [] {
    GTEXT_CSS_Registry * made = nullptr;
    gtext_css_registry_new(nullptr, &made);
    return made;
  }();
  return r;
}

const char * const kTexts[] = {
    "@function --a() { result: 10px } #b { --r: --a(); width: --a() }",
    "@function --a() { result: 42px } #h1 { --r: --a() } #b { --s: --a() }",
    "@keyframes k { from { width: 0px } to { width: 100px } } #b { animation: k 10s linear -5s }",
    "::part(pb) { z-index: sibling-index(); order: sibling-count(); color: red }",
    ":host { color: blue; font-family: foo } :host::part(pa) { color: green } #c { font-family: inherit }",
    "@scope (:host) { :scope { margin-top: 3px } div { margin-top: 4px } }",
    "@mixin --m(--c: red) { color: var(--c) } #c { @apply --m(teal) }",
    "@counter-style cs { system: cyclic; symbols: a } #b { list-style-type: cs; font-family: bar } ::slotted(*) { color: pink }",
    "#a { width: calc(sibling-index() * 5px); font-family: baz } #h2 { color: orange }",
    "x{",
    "@layer l1, l2; @layer l1 { #b { color: gold } } #b { color: navy }",
    "@media print { #b { width: 1px } } #b { width: 2px } @font-face { font-family: foo; src: local(x) }",
    "@keyframes k { from { color: red } to { color: blue } } #h1 { animation: k 4s linear -1s } #a { animation: k 4s linear -3s }",
    "@function --a(--x) returns <length> { result: calc(var(--x) * 2) } #b { --r: --a(4px) } #c { --s: --a(5px) }",
};

const char * const kRules[] = {
    "#b { color: red }", "@function --a() { result: 7px }", "@keyframes k { from { width: 5px } to { width: 6px } }", "@media screen { #c { color: gold } }", "::part(pb) { width: 9px }",
    "bogus {{", "@mixin --m(--c: red) { color: var(--c) }", "#h1 { --r: --a() }",
};

const char * const kProbeProps[] = {"color", "width", "margin-top", "z-index", "order", "font-family", "list-style-type", "animation-name", "--r", "--s", "display"};

/// The timeline of the harness: every animation began at 0 and is read there, so that a sheet with `@keyframes` and an `animation` is sampled (the document built again is given the same).
GTEXT_CSS_Status timeline_time(void *, const void *, const GTEXT_CSS_Selector_List *, const GTEXT_CSS_Anim_Effect *, double * ms, bool * known) {
  *ms = 0.0;
  *known = true;
  return GTEXT_CSS_OK;
}

uint64_t timeline_version(void *) {
  return 0;
}

GTEXT_CSSOM_Layout_Interface timeline_layout() {
  GTEXT_CSSOM_Layout_Interface l;
  std::memset(&l, 0, sizeof l);
  l.size = sizeof l;
  l.animation_time = &timeline_time;
  l.timeline_version = &timeline_version;
  return l;
}

const GTEXT_CSSOM_Layout_Interface kTimeline = timeline_layout();

std::string serialize_sheet(const GTEXT_CSSOM_Sheet * s) {
  std::string out;
  GTEXT_Markup_Sink sink;
  std::memset(&sink, 0, sizeof sink);
  sink.user = &out;
  sink.write = [](void * u, const char * p, size_t n) {
    static_cast<std::string *>(u)->append(p, n);
    return GTEXT_MARKUP_OK;
  };
  gtext_cssom_sheet_serialize(s, &sink);
  return out;
}

std::string resolved(GTEXT_CSSOM_Decl * d, const char * property) {
  char * out = nullptr;
  size_t n = 0;
  const GTEXT_CSS_Status st = gtext_cssom_decl_get_property_value(d, property, std::strlen(property), &out, &n);
  if (st != GTEXT_CSS_OK) {
    return std::string("<status ") + std::to_string(static_cast<int>(st)) + ">";
  }
  std::string s(out, n);
  gtext_cssom_buffer_free(gtext_cssom_document_allocator(gtext_cssom_decl_document(d)), out);
  return s;
}

/// The tree of the harness, made the same for the live document and the fresh one: a document element `d0` and a host `h1` in the document; in the shadow tree of `h1` an element `a` (a part
/// `pa` of `h1`), a host `h2` (a part `pb` of `h1` as well, through exportparts) and a `slot`; in the shadow tree of `h2` two elements `b` and `c` (`b` is a part `pb` of `h2`).
struct Tree {
  synth::Tree t;
  int d0 = 0, h1 = 0, sr1 = 0, a = 0, h2 = 0, sr2 = 0, b = 0, c = 0;
  std::vector<int> probes;
  Tree() {
    t.table.inheritance_parent = [](void * user, GTEXT_CSS_Element_Handle h) -> GTEXT_CSS_Element_Handle {
      synth::Tree * tree = static_cast<synth::Tree *>(user);
      const synth::El & e = tree->e[synth::Tree::idx(h)];
      return synth::Tree::H(e.parent ? e.parent : e.host);
    };
    t.table.sibling_index = [](void * user, GTEXT_CSS_Element_Handle h) -> size_t {
      synth::Tree * tree = static_cast<synth::Tree *>(user);
      const int me = synth::Tree::idx(h);
      size_t n = 0;
      for (int i = 1; i <= me; i++) {
        n += tree->e[i].parent == tree->e[me].parent && tree->e[i].scope == tree->e[me].scope;
      }
      return n;
    };
    t.table.sibling_count = [](void * user, GTEXT_CSS_Element_Handle h) -> size_t {
      synth::Tree * tree = static_cast<synth::Tree *>(user);
      const int me = synth::Tree::idx(h);
      size_t n = 0;
      for (size_t i = 1; i < tree->e.size(); i++) {
        n += tree->e[i].parent == tree->e[me].parent && tree->e[i].scope == tree->e[me].scope;
      }
      return n;
    };
    d0 = t.add(0, "div", "d0");
    h1 = t.add(0, "div", "h1");
    sr1 = t.attach_shadow(h1);
    a = t.add_in_shadow(sr1, "div", "a");
    h2 = t.add_in_shadow(sr1, "div", "h2");
    sr2 = t.attach_shadow(h2);
    b = t.add_in_shadow(sr2, "p", "b");
    c = t.add_in_shadow(sr2, "p", "c");
    t.e[a].parts.insert({h1, "pa"});
    t.e[h2].parts.insert({h1, "pb"});
    t.e[b].parts.insert({h2, "pb"});
    t.e[b].parts.insert({h1, "pb"});
    probes = {d0, h1, a, h2, b, c};
  }
};

/// A document over a tree, with its three tree scopes (the document's and the two shadow trees').
struct Doc {
  GTEXT_CSSOM_Document * doc = nullptr;
  GTEXT_CSS_Selector_Match_Options mo{};
  GTEXT_CSSOM_Scope * own[3] = {nullptr, nullptr, nullptr};   ///< the scopes made here (the document's is not)
  GTEXT_CSSOM_Scope * scopes[3] = {nullptr, nullptr, nullptr};
  bool ok = false;
  Doc(Tree & tree, const GTEXT_Allocator * alloc) {
    mo = gtext_css_selector_match_options_default();
    mo.html_document = true;
    GTEXT_CSSOM_Config c = gtext_cssom_config_default();
    c.registry = registry();
    c.allocator = alloc;
    c.element_interface = &tree.t.table;
    c.match_options = &mo;
    c.layout = &kTimeline;
    if (gtext_cssom_document_new(&c, &doc) != GTEXT_CSS_OK) {
      return;
    }
    scopes[0] = gtext_cssom_document_scope(doc);
    const int trees[2] = {tree.sr1, tree.sr2};
    for (int i = 0; i < 2; i++) {
      GTEXT_CSSOM_Scope_Options o = gtext_cssom_scope_options_default();
      o.handle = synth::Tree::scope_handle(trees[i]);
      o.shadow = true;
      o.parent = scopes[i];
      if (gtext_cssom_scope_new(doc, &o, &own[i + 1]) != GTEXT_CSS_OK) {
        return;
      }
      scopes[i + 1] = own[i + 1];
    }
    ok = true;
  }
  /// The scopes made here are released before the sheets the caller holds and the document last, as the tests of the document layer release them.
  void release_scopes() {
    for (GTEXT_CSSOM_Scope *& s : own) {
      gtext_cssom_scope_release(s);
      s = nullptr;
    }
  }
  ~Doc() {
    release_scopes();
    gtext_cssom_document_release(doc);
  }
  Doc(const Doc &) = delete;
  Doc & operator=(const Doc &) = delete;
};

struct Probe {
  std::string value;
  uint32_t context = 0;
};

/// The answers of a document for every probe element and property, as one text, and the contexts the computed values of the font and list properties refer to, as the number of the scope's rank.
std::string read_all(Tree & tree, Doc & d, std::vector<int> * contexts) {
  std::string out;
  for (int el : tree.probes) {
    GTEXT_CSSOM_Decl * decl = nullptr;
    const GTEXT_CSS_Status st = gtext_cssom_computed_style(d.doc, synth::Tree::H(el), nullptr, 0, &decl);
    if (st != GTEXT_CSS_OK) {
      out += "<" + std::to_string(static_cast<int>(st)) + ">|";
      continue;
    }
    for (const char * p : kProbeProps) {
      out += resolved(decl, p);
      out += '|';
    }
    out += '\n';
    gtext_cssom_decl_release(decl);
    if (contexts) {
      GTEXT_CSS_Computed_Style * style = nullptr;
      if (gtext_cssom_document_after_change_style(d.doc, synth::Tree::H(el), nullptr, 0, &style) == GTEXT_CSS_OK && style) {
        for (const char * p : {"font-family", "list-style-type", "animation-name", "color"}) {
          const GTEXT_CSS_Property_Id id = gtext_css_registry_find_property(registry(), p, std::strlen(p));
          contexts->push_back(static_cast<int>(gtext_css_computed_declaration_context(style, id)));
        }
        gtext_css_computed_free(style);
      }
    }
  }
  return out;
}

struct Held {
  GTEXT_CSSOM_Sheet * sheet = nullptr;
  int scope = -1;   ///< the scope that lists it, or -1
};

struct World {
  Fault fa;
  Tree tree;
  Doc * doc = nullptr;
  std::vector<Held> held;
  std::vector<GTEXT_CSSOM_Sheet *> model[3];   ///< what each scope has to list, in order: the harness's own account of its operations
  /// The operations that took effect, in order, for the document that is made again: the sheet is the index among the sheets held, `scope` the scope, `text` the text, `at` a place or a flag.
  struct Rec {
    int op = 0;
    size_t sheet = 0, at = 0;
    int scope = 0;
    std::string text;
  };
  std::vector<Rec> log;
  std::string input;
};

/// What each scope lists, as a text.
std::string listing(Doc & d) {
  std::string out;
  for (int s = 0; s < 3; s++) {
    out += "scope " + std::to_string(s) + ":";
    const size_t n = gtext_cssom_scope_sheet_count(d.scopes[s]);
    for (size_t i = 0; i < n; i++) {
      GTEXT_CSSOM_Sheet * sh = gtext_cssom_scope_sheet_at(d.scopes[s], i);   // retained
      out += "[" + serialize_sheet(sh) + (gtext_cssom_sheet_disabled(sh) ? " disabled" : "") + "]";
      gtext_cssom_sheet_release(sh);
    }
    out += "\n";
  }
  return out;
}

/// The document made again by the operations that took effect, in order, on a document that has no failure and no history of its own: the cached index, the sets of names and the
/// computed styles of the live one are what could differ from it. (Reading the state back through the serialization of a sheet was the first form of this reference, and it found that the
/// serialization of an `@function` rule has no body: the rule is written as `@function --a() { }`, which is the gap of CSSFunctionDeclarations that the document of this fuzzer cannot go through.)
bool fresh_reads(World & w, std::string * out, std::vector<int> * contexts) {
  Tree tree;
  Doc fresh(tree, nullptr);
  if (!fresh.ok) {
    return false;
  }
  std::vector<GTEXT_CSSOM_Sheet *> held;
  std::vector<int> where;
  auto in_scope = [&](size_t i) { return i < held.size() && where[i] >= 0; };
  for (const World::Rec & r : w.log) {
    switch (r.op) {
    case 0: {
      GTEXT_CSSOM_Sheet * sh = nullptr;
      if (gtext_cssom_sheet_new_parsed(fresh.doc, r.text.data(), r.text.size(), nullptr, &sh) != GTEXT_CSS_OK) {
        return false;
      }
      if (gtext_cssom_scope_insert_sheet(fresh.scopes[r.scope], sh, gtext_cssom_scope_sheet_count(fresh.scopes[r.scope]), nullptr) != GTEXT_CSS_OK) {
        gtext_cssom_sheet_release(sh);
        return false;
      }
      if (held.size() < 8) {
        held.push_back(sh);
        where.push_back(r.scope);
      }
      else {
        gtext_cssom_sheet_release(sh);
      }
      break;
    }
    case 1:
      if (in_scope(r.sheet)) {
        gtext_cssom_scope_remove_sheet(fresh.scopes[where[r.sheet]], held[r.sheet], nullptr);
        where[r.sheet] = -1;
      }
      break;
    case 2:
      if (in_scope(r.sheet)) {
        GTEXT_CSSOM_Scope * scope = fresh.scopes[where[r.sheet]];
        GTEXT_CSSOM_Sheet * sh = nullptr;
        if (gtext_cssom_sheet_new_parsed(fresh.doc, r.text.data(), r.text.size(), nullptr, &sh) != GTEXT_CSS_OK) {
          return false;
        }
        gtext_cssom_scope_remove_sheet(scope, held[r.sheet], nullptr);
        gtext_cssom_sheet_release(held[r.sheet]);
        held[r.sheet] = sh;
        if (gtext_cssom_scope_insert_sheet(scope, sh, r.at, nullptr) != GTEXT_CSS_OK) {
          return false;
        }
      }
      break;
    case 3:
      if (r.sheet < held.size()) {
        GTEXT_CSSOM_Rule * rule = nullptr;
        gtext_cssom_sheet_insert_rule(held[r.sheet], r.text.data(), r.text.size(), 0, &rule, nullptr);
        gtext_cssom_rule_release(rule);
      }
      break;
    case 4:
      if (r.sheet < held.size()) {
        gtext_cssom_sheet_delete_rule(held[r.sheet], 0, nullptr);
      }
      break;
    case 5:
      if (r.sheet < held.size()) {
        gtext_cssom_sheet_set_disabled(held[r.sheet], r.at != 0, nullptr);
      }
      break;
    case 6:
      if (in_scope(r.sheet)) {
        GTEXT_CSSOM_Scope * scope = fresh.scopes[where[r.sheet]];
        gtext_cssom_scope_remove_sheet(scope, held[r.sheet], nullptr);
        gtext_cssom_scope_insert_sheet(scope, held[r.sheet], r.at, nullptr);
      }
      break;
    default:
      break;
    }
  }
  *out = read_all(tree, fresh, contexts);
  fresh.release_scopes();
  for (GTEXT_CSSOM_Sheet * sh : held) {
    gtext_cssom_sheet_release(sh);
  }
  return true;
}

/// The scope lists what the operations put in it, in the order they put it: a sheet is listed until it is taken out, and a move puts it where it was asked to.
void check_model(World & w, const char * after) {
  for (int s = 0; s < 3; s++) {
    const size_t n = gtext_cssom_scope_sheet_count(w.doc->scopes[s]);
    bool same = n == w.model[s].size();
    for (size_t i = 0; same && i < n; i++) {
      GTEXT_CSSOM_Sheet * listed = gtext_cssom_scope_sheet_at(w.doc->scopes[s], i);   // retained
      same = listed == w.model[s][i];
      gtext_cssom_sheet_release(listed);
    }
    if (!same) {
      fail("a scope does not list the sheets the operations put in it, in order", std::string(after) + " scope " + std::to_string(s) + "\n" + listing(*w.doc), w.input);
    }
  }
}

void check(World & w, const char * after) {
  std::string live, fresh;
  std::vector<int> live_ctx, fresh_ctx;
  live = read_all(w.tree, *w.doc, &live_ctx);
  if (!fresh_reads(w, &fresh, &fresh_ctx)) {
    return;
  }
  if (live != fresh) {
    fail("a computed value differs from the document built again from the state of the live one", std::string(after) + "\nlive:\n" + live + "fresh:\n" + fresh + "scopes:\n" + listing(*w.doc), w.input);
  }
  if (live_ctx != fresh_ctx) {
    std::string d;
    for (size_t i = 0; i < live_ctx.size() && i < fresh_ctx.size(); i++) {
      d += std::to_string(live_ctx[i]) + "/" + std::to_string(fresh_ctx[i]) + " ";
    }
    fail("the tree scope a computed value refers to differs from the document built again", std::string(after) + "\n" + d + "\n" + listing(*w.doc), w.input);
  }
}

}  // namespace cssom_scopefuzz

extern "C" int LLVMFuzzerTestOneInput(const uint8_t * data, size_t size) {
  using namespace cssom_scopefuzz;
  if (size < 4) {
    return 0;
  }
  const std::string input(reinterpret_cast<const char *>(data), size);
  const bool armed = (data[0] & 1) != 0;
  const size_t fault_n = 1 + ((static_cast<size_t>(data[1]) | (static_cast<size_t>(data[2]) << 8)) % 3000);
  const size_t fault_op = data[3] % 40;
  size_t ops = 0;
  bool checked = false;
  World w;
  w.input = input;
  {
    Doc doc(w.tree, &w.fa.alloc);
    if (!doc.ok) {
      return 0;
    }
    w.doc = &doc;
    for (size_t at = 4; at + 6 <= size && ops < 40; at += 6, ops++) {
      const uint8_t op = data[at] % 8, a = data[at + 1], b = data[at + 2], t = data[at + 3];
      const bool faults = armed && ops == fault_op;
      const char * what = "?";
      const bool lists = op == 0 || op == 1;   // the operations whose failure must leave the lists of the scopes as they were
      const std::string before = lists ? listing(doc) : std::string();
      if (faults) {
        w.fa.arm(fault_n);
      }
      GTEXT_CSS_Status st = GTEXT_CSS_OK;
      Held * h = w.held.empty() ? nullptr : &w.held[a % w.held.size()];
      const size_t held_index = w.held.empty() ? 0 : a % w.held.size();
      World::Rec rec;   // what the operation did to the document, when it did something
      bool took = false;
      switch (op) {
      case 0: {   // a new sheet at the end of a scope
        what = "insert";
        const char * text = kTexts[t % (sizeof kTexts / sizeof *kTexts)];
        GTEXT_CSSOM_Sheet * sh = nullptr;
        st = gtext_cssom_sheet_new_parsed(doc.doc, text, std::strlen(text), nullptr, &sh);
        if (sh) {
          const int scope = b % 3;
          if (st == GTEXT_CSS_OK) {
            st = gtext_cssom_scope_insert_sheet(doc.scopes[scope], sh, gtext_cssom_scope_sheet_count(doc.scopes[scope]), nullptr);
          }
          if (st == GTEXT_CSS_OK) {
            w.model[scope].push_back(sh);
            rec.op = 0;
            rec.scope = scope;
            rec.text = text;
            took = true;
          }
          if (w.held.size() < 8) {
            Held made;
            made.sheet = sh;
            made.scope = st == GTEXT_CSS_OK ? scope : -1;
            w.held.push_back(made);
          }
          else {
            gtext_cssom_sheet_release(sh);   // the scope keeps the ones it lists
          }
        }
        break;
      }
      case 1: {   // take one out of its scope
        what = "remove";
        if (h && h->scope >= 0) {
          st = gtext_cssom_scope_remove_sheet(doc.scopes[h->scope], h->sheet, nullptr);
          if (st == GTEXT_CSS_OK) {
            std::vector<GTEXT_CSSOM_Sheet *> & m = w.model[h->scope];
            m.erase(std::find(m.begin(), m.end(), h->sheet));
            h->scope = -1;
            rec.op = 1;
            rec.sheet = held_index;
            took = true;
          }
        }
        break;
      }
      case 2: {   // the text of a style element changes: a new sheet of the new text takes the old one's place
        what = "replace";
        if (h && h->scope >= 0) {
          const char * text = kTexts[t % (sizeof kTexts / sizeof *kTexts)];
          GTEXT_CSSOM_Scope * scope = doc.scopes[h->scope];
          std::vector<GTEXT_CSSOM_Sheet *> & m = w.model[h->scope];
          const size_t at = static_cast<size_t>(std::find(m.begin(), m.end(), h->sheet) - m.begin());
          GTEXT_CSSOM_Sheet * fresh = nullptr;
          st = gtext_cssom_sheet_new_parsed(doc.doc, text, std::strlen(text), nullptr, &fresh);
          if (st == GTEXT_CSS_OK) {
            st = gtext_cssom_scope_remove_sheet(scope, h->sheet, nullptr);
            if (st == GTEXT_CSS_OK) {
              m.erase(m.begin() + static_cast<std::ptrdiff_t>(at));
              const int number = h->scope;
              gtext_cssom_sheet_release(h->sheet);
              h->sheet = fresh;
              h->scope = -1;
              rec.op = 1;   // the old sheet is out of the scope, whatever happens to the new one
              rec.sheet = held_index;
              took = true;
              st = gtext_cssom_scope_insert_sheet(scope, fresh, at, nullptr);
              if (st == GTEXT_CSS_OK) {
                m.insert(m.begin() + static_cast<std::ptrdiff_t>(at), fresh);
                h->scope = number;
                rec.op = 2;
                rec.at = at;
                rec.text = text;
              }
              fresh = nullptr;
            }
          }
          if (fresh) {
            gtext_cssom_sheet_release(fresh);
          }
        }
        break;
      }
      case 3: {   // insertRule
        what = "insertRule";
        if (h) {
          const char * text = kRules[t % (sizeof kRules / sizeof *kRules)];
          GTEXT_CSSOM_Rule * r = nullptr;
          st = gtext_cssom_sheet_insert_rule(h->sheet, text, std::strlen(text), 0, &r, nullptr);
          gtext_cssom_rule_release(r);
          if (st == GTEXT_CSS_OK) {
            rec.op = 3;
            rec.sheet = held_index;
            rec.text = text;
            took = true;
          }
        }
        break;
      }
      case 4: {   // deleteRule
        what = "deleteRule";
        if (h) {
          st = gtext_cssom_sheet_delete_rule(h->sheet, 0, nullptr);
          if (st == GTEXT_CSS_OK) {
            rec.op = 4;
            rec.sheet = held_index;
            took = true;
          }
        }
        break;
      }
      case 5: {   // disable or enable
        what = "disabled";
        if (h) {
          st = gtext_cssom_sheet_set_disabled(h->sheet, (b & 1) != 0, nullptr);
          if (st == GTEXT_CSS_OK) {
            rec.op = 5;
            rec.sheet = held_index;
            rec.at = b & 1;
            took = true;
          }
        }
        break;
      }
      case 6: {   // move to another place of its scope (two calls: a failure of the second leaves it out, and the harness says so)
        what = "move";
        if (h && h->scope >= 0) {
          GTEXT_CSSOM_Scope * scope = doc.scopes[h->scope];
          const int number = h->scope;
          st = gtext_cssom_scope_remove_sheet(scope, h->sheet, nullptr);
          if (st == GTEXT_CSS_OK) {
            std::vector<GTEXT_CSSOM_Sheet *> & m = w.model[number];
            m.erase(std::find(m.begin(), m.end(), h->sheet));
            h->scope = -1;
            rec.op = 1;   // out of the scope, whatever happens to the second call
            rec.sheet = held_index;
            took = true;
            const size_t n = gtext_cssom_scope_sheet_count(scope);
            st = gtext_cssom_scope_insert_sheet(scope, h->sheet, b % (n + 1), nullptr);
            if (st == GTEXT_CSS_OK) {
              m.insert(m.begin() + static_cast<std::ptrdiff_t>(b % (n + 1)), h->sheet);
              h->scope = number;
              rec.op = 6;
              rec.at = b % (n + 1);
            }
          }
        }
        break;
      }
      case 7:
      default:
        what = "read";
        break;
      }
      if (took) {
        w.log.push_back(rec);
      }
      const bool hit = faults && w.fa.failed;
      if (faults) {
        w.fa.disarm();
      }
      if (hit && st != GTEXT_CSS_OK && st != GTEXT_CSS_E_OOM) {
        fail("a failed allocation was reported as something else than out of memory", std::string(what) + " status " + std::to_string(static_cast<int>(st)), input);
      }
      if (lists && st != GTEXT_CSS_OK && listing(doc) != before) {
        fail("a failed insertion or removal of a sheet changed what a scope lists", std::string(what) + " status " + std::to_string(static_cast<int>(st)) + "\nbefore:\n" + before + "after:\n" + listing(doc), input);
      }
      check_model(w, what);
      checked = op == 7;
      if (checked) {
        check(w, what);
      }
    }
    if (!checked) {
      check(w, "the end");
    }
    doc.release_scopes();
    for (Held & held : w.held) {
      gtext_cssom_sheet_release(held.sheet);
    }
    w.held.clear();
    w.doc = nullptr;
  }
  if (!w.fa.live.empty()) {
    fail("the document and what it made were released and the allocator still holds memory", std::to_string(w.fa.live.size()) + " blocks", input);
  }
  return 0;
}
