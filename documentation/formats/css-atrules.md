# CSS at-rules: the typed model, the typed views and the set

Headers: `css_atrule.h`, `css_font_rules.h`, `css_counter_style.h`, `css_keyframes.h`, `css_page.h`, `css_atrule_set.h`.

The generic parser (`css_core.h`) returns every at-rule as a rule with a name, a prelude and a block. This layer reads the at-rules the pinned drafts list into a typed, immutable,
reference counted `GTEXT_CSS_Atrule`, and builds from them the structures a renderer asks for. Nothing here lays out a page, loads a font or generates a counter.

## The model

`gtext_css_atrule_parse(registry, rule, options, &out, &result)` reads one rule. The result has a `kind` (`gtext_css_atrule_kind_name()` names it), the decoded names of the
prelude, the **descriptors** (or, for a keyframe, a page or `@position-try`, the **declarations**), and the nested rules (keyframe blocks, margin rules, feature blocks). Every
descriptor goes through the registry's grammar for it and is kept as a typed value and as its canonical text.

- An invalid or unknown descriptor is dropped with a diagnostic (`gtext_css_atrule_diagnostic()`); the rule stands. What the registry's grammar cannot say is checked after it: the weights of `additive-symbols` must strictly descend, a `range` must not run backwards, `fallback` is never `none`, the `font-family` of an `@font-face` is a name and not a generic family, a feature tag of `font-feature-settings` is four ASCII characters, `override-colors` takes no `currentcolor`. A page descriptor may be `!important`; an `@page` block takes only margin rules, and an `@font-feature-values` block only feature blocks. Each diagnostic names the sentence of the draft that decides it.
- A rule is ignored as a whole (`result.valid` false, nothing returned) only where the served text says so: `@keyframes` named by a CSS-wide keyword or `none`, `@font-palette-values`
  without `font-family`, a `@counter-style` named `none`, `decimal`, `disc`, `circle`, `square`, `disclosure-open` or `disclosure-closed`, an `@property` that would not register (a prelude that is not `<custom-property-name>#` or, for the statement, `<custom-property-name> <css-type>? [: <declaration-value>? ]?`, an `initial-value` that is of the syntax and needs the element: every descriptor is optional, and a descriptor that is invalid is ignored), `@page` with an invalid selector, a rule in a place that does not allow it (`options.parent`: an `@font-face` in a style rule, a margin rule outside `@page`).
- A rule that is valid and defines nothing says so (`gtext_css_atrule_defines_nothing()`): an `@font-face` without `font-family` or `src` is not considered, a `@counter-style`
  with too few symbols for its system defines nothing.
- `gtext_css_atrule_serialize()` writes the rule as CSSOM's "serialize a CSS rule" does. The text parses back to a rule that serializes to the same bytes.
- The preludes that are not valid make the rule invalid (`result.valid` false): an `@import` or `@namespace` with a block, or without a URL (an `@namespace` is a prefix and a URL and nothing else), an `@layer` statement that is not a comma separated list of layer names (names are identifiers joined by `.` with no white space around the dots) and an `@layer` block with more than one. `@import` and `@namespace` are written with their URL as CSSOM writes it, `url("...")`, whatever the author wrote (`url(a.css)`, `"a.css"`), the words after it in the order they were found and the media query list as `mediaText` writes it; an `@layer` statement is written with a semicolon.
- `@mixin`, `@apply` and `@contents` (CSS Functions and Mixins 1) are kinds of their own (applied when a sheet is compiled: see the manual of the custom properties, "Mixins"): the preludes are read (`@mixin` takes a name of two dashes with optional parameters, no name twice and a default that is a value of its type, and a block; `@apply` a dashed identifier or a dashed function of declaration values, which may not hold a top-level `!`; `@contents` none), and the places are checked: a `@mixin` where a `@keyframes` is valid, an `@apply` in the body of a style rule or of a mixin, an `@contents` anywhere in a mixin body, an `@layer` nowhere in one (`GTEXT_CSS_Atrule_Options::in_mixin`, `GTEXT_CSS_Parent::in_mixin`). A mixin body is read as a style rule's is, so its selectors are relative ones. `@private` is valid only in a style rule or a nested group rule of one and stays a preserved kind (it has no interface in the CSSOM); it defines private custom properties (see the manual of the custom properties).
- `gtext_css_atrule_validity_init()` fills a `GTEXT_CSS_Validity`: a parse given it drops an at-rule that is invalid where it stands, as Syntax says an invalid rule is dropped, and keeps the same tree as a parse without it when every at-rule is valid.

`gtext_css_atrule_ledger_row()` is the table of which kinds parse, validate, serialize, apply and are typed.

- `@font-face src` is a forgiving list (Fonts 4, 4.3.1): each comma separated component is judged alone, the valid ones are kept, and the descriptor is dropped only when none is valid.
- A keyframe selector is `from`, `to`, a `<percentage [0,100]>` or a `<timeline-range-name>` with one, and a percentage may be a math function that is one (`calc(10% + 5%)`, `min(20%, 50%)`: Values 4 clamps its value to 0 to 100, so one that comes to 150% is 100%, and one of another type, `calc(10px)`, is not a selector). A calculation that comes to a percentage has that offset and is a frame of the normalized list (the serialization keeps it as written); a selector that names a range has none there, and its range and percentage are in `blocks` for the sampler to place on a timeline. A calculation that needs the element it is applied to (`sibling-index()`) is valid and is read by no animation, since a rule is shared by every element that names it and the pinned text does not say when such a selector is resolved. `gtext_css_keyframe_selector_parse()` reads one selector from text (what a script's string `offset` is). An empty string is not a keyframes name.

## Typed views

Each `_from_atrule()` reads the canonical text of the descriptors and returns an owned struct of plain C types.

- `GTEXT_CSS_Font_Face`: the family (decoded, with a `family_key` folded by Unicode full case folding), `src` entries (`url` or `local`, `format` with a bit, `tech` bits), style with
  the oblique range, closed weight and width ranges, `unicode-range` merged, sorted and non-overlapping (`U+4??` is `U+400-4FF`; `U+0-10FFFF` when absent), feature and variation
  settings, `font-display`, the metric overrides, `size-adjust`, and a `present` bit set that tells `auto` from absent. `gtext_css_font_face_defined()` says whether the rule has both
  `font-family` and `src`.
- `GTEXT_CSS_Feature_Values`: the families and, for each of the seven feature types, name to integers. `GTEXT_CSS_Palette_Values`: the dashed name, families, base palette, and the
  override colors as text in their declared space. `GTEXT_CSS_Color_Profile`: name, source, rendering intent, components.
- `GTEXT_CSS_Counter_Style`: system (with the fixed first value), symbols, additive tuples, negative, prefix, suffix, range, pad, fallback, speak-as, and whether the counts are valid for the system.
- `GTEXT_CSS_Keyframes`: the name, the number of blocks, and the **normalized** frames: offsets strictly ascending, blocks of one offset merged in document order, the later declaration
  of a property winning. `!important` declarations and the `animation-*` properties are not in a keyframe.
- `css_page.h`: page selectors with their specificity `(f, g, h)` and `gtext_css_page_matches()`, a pure function of the page name, first, blank and side.

## The set

`GTEXT_CSS_Atrule_Set` collects the at-rules of a document's trees in order, and finds them.

1. `gtext_css_atrule_set_new()`, then `gtext_css_atrule_set_add_tree()` for each sheet in document order. A conditional group (`@media`, `@supports`, `@when`, `@else`, `@container`) holds when
   the set's `conditions` say so; a group that is false contributes nothing, and declares no layer. Without `conditions`, a group that holds a rule the set collects is
   `GTEXT_CSS_E_UNSUPPORTED`, never a guess. `@layer` statements and blocks order the rules; the walk uses no recursion.
2. `gtext_css_atrule_set_freeze()` assigns the layer ranks, types every rule, resolves the counter style chains and merges the feature values.
3. The finds. Everything they return belongs to the set. The last rule of a name in the highest layer wins: keyframes, counter styles, `@position-try`, palettes (by name and family),
   color profiles; `gtext_css_atrule_set_view_transition()` gives the last `@view-transition`. `gtext_css_atrule_set_font_faces()` gives the defined faces of a family key in cascade
   order. `gtext_css_atrule_set_feature_values()` gives the merge of every `@font-feature-values` rule for a family (a later name replaces an earlier one, per type; names sorted).
   `gtext_css_atrule_set_page_collect()` gives the `@page` rules that match a page in the order of the page cascade: layer rank, then specificity, then place.

A counter style's `extends` chain is followed to a base (a cycle makes each style on it extend `decimal`: `extends_cycle`, `resolved_system` numeric), and its `fallback` chain is followed
with a cycle cut at its first repeat (`fallback_cycle`). Both walks are linear in the number of styles however long the chains.

Names are scoped to the set's `context` (one set for the document and one for each shadow tree). Container names are not.

**Tree scopes.** `@font-face`, `@font-feature-values`, `@keyframes`, `@counter-style`, `@color-profile` and `@font-palette-values` define global tree-scoped names (CSS Shadow Module 1,
"Tree-Scoped Names and References"): a reference finds the name in the tree scope of the declaration that holds it and, if that tree has none, in the tree of the host, and so on up. Make a set for
each tree scope with the `context` of that scope, and link each set to the one above it with `gtext_css_atrule_set_set_parent()` (from the outside in: the counter styles of a frozen set are
resolved against its parent at that call). The finds that take a reference of a nested tree scope are `gtext_css_atrule_set_font_faces_in()`, `_feature_values_in()`, `_palette_values_in()`,
`_color_profile_in()`, `_counter_style_in()` and `gtext_css_atrule_set_keyframes_in()`: each searches the set and then its parents, stops at the first tree that has the name (a family that a shadow
tree defines is not completed by the faces or the feature values of the document's family of the same name), and says the context of the set it was found in. The `extends` and `fallback` names of
a counter style are references of the tree the rule is in and are resolved the same way. The tree scope whose names a computed value refers to is
`gtext_css_computed_declaration_context(style, property)`: the context of the declaration that gave the value (`font-family`, `list-style-type`, `font-palette`, a `color()`'s profile), which an inherited
value keeps, so that an element of a shadow tree that inherits `font-family` from the document's `body` finds the document's `@font-face` and one that an outer tree's `::part()` rule styles finds
the outer tree's. `@position-try` names are not searched up the trees: the pinned drafts do not say they are tree-scoped.

## Limits

`max_descriptors` and `max_children` bound a rule, `max_list` the lists it unfolds; the set has `max_rules` and `max_rule_depth`. A limit is a status with no partial result.

An example: a `@counter-style` rule whose descriptors the draft refuses (a backwards `range`, `fallback: none`) is kept without them.

```c
#include <ghoti.io/text/css.h>
#include <stdio.h>
#include <string.h>

/* An at-rule is typed data: what the grammar and the rules of the draft refuse is dropped with a diagnostic, and the rest is kept. */
static void atrule_counter_style(void) {
  GTEXT_CSS_Registry * registry = NULL;
  if (gtext_css_registry_new(NULL, &registry) != GTEXT_CSS_OK) {
    return;
  }
  const char * css = "@counter-style roman { system: additive; additive-symbols: 10 X, 5 V, 1 I; range: 10 1; fallback: none; suffix: \". \" }";
  GTEXT_CSS_Tree * tree = NULL;
  if (gtext_css_parse_stylesheet(css, strlen(css), NULL, &tree, NULL) == GTEXT_CSS_OK) {
    GTEXT_CSS_Atrule_Options options = gtext_css_atrule_options_default();
    GTEXT_CSS_Atrule * rule = NULL;
    GTEXT_CSS_Atrule_Result result;
    if (gtext_css_atrule_parse(registry, &tree->rules[0], &options, &rule, &result) == GTEXT_CSS_OK && result.valid) {
      printf("%zu descriptors kept, %zu diagnostics\n", gtext_css_atrule_descriptor_count(rule), result.diagnostic_total);
      char * text = NULL;
      size_t length = 0;
      if (gtext_css_atrule_serialize_buffer(rule, NULL, &text, &length) == GTEXT_CSS_OK) {
        printf("%s\n", text);
        gtext_css_atrule_buffer_free(NULL, text);
      }
    }
    gtext_css_atrule_free(rule);
    gtext_css_tree_free(tree);
  }
  gtext_css_registry_free(registry);
}
```

prints

```
3 descriptors kept, 2 diagnostics
@counter-style roman { system: additive; additive-symbols: 10 X, 5 V, 1 I; suffix: ". "; }
```

The validity of an `@property` rule is the answer of the code that registers it. Every descriptor is optional ("While the <custom-property-name> is required, all of the descriptors
are optional"), the prelude may list names, and `@property --gap <length>: 4px;` is the same rule in the statement form: the model keeps the descriptors that are in effect
(`syntax` and `inherits` are always there, with `*` and `true` for what the rule omits or has ignored; an `initial-value` that is ignored is not), the statement's `syntax` and
`initial-value` are there as if it had written them, and the rule is written in the block form
(`@property --gap { syntax: "<length>"; inherits: true; initial-value: 4px; }`).

```c
#include <ghoti.io/text/css.h>
#include <stdio.h>
#include <string.h>

/* The validity of an @property rule is the answer of the code that registers it. */
static void atrule_property(void) {
  GTEXT_CSS_Registry * registry = NULL;
  if (gtext_css_registry_new(NULL, &registry) != GTEXT_CSS_OK) {
    return;
  }
  const char * rules[] = {"@property --gap { syntax: \"<length>\"; inherits: false; initial-value: 4px }", "@property --gap { syntax: \"<length>\"; inherits: false; initial-value: 4em }",
                          "@property --any { }", "@property gap <length>: 4px;"};
  for (size_t i = 0; i < sizeof rules / sizeof *rules; i++) {
    GTEXT_CSS_Tree * tree = NULL;
    if (gtext_css_parse_stylesheet(rules[i], strlen(rules[i]), NULL, &tree, NULL) != GTEXT_CSS_OK) {
      continue;
    }
    GTEXT_CSS_Atrule_Options options = gtext_css_atrule_options_default();
    GTEXT_CSS_Atrule * rule = NULL;
    GTEXT_CSS_Atrule_Result result;
    if (gtext_css_atrule_parse(registry, &tree->rules[0], &options, &rule, &result) == GTEXT_CSS_OK) {
      printf("rule %zu: %s\n", i + 1, result.valid ? "valid" : "invalid");
    }
    gtext_css_atrule_free(rule);
    gtext_css_tree_free(tree);
  }
  gtext_css_registry_free(registry);
}
```

prints

```
rule 1: valid
rule 2: invalid
rule 3: valid
rule 4: invalid
```
