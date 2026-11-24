@page format_css_computed Computed values, shorthands and logical properties

# Computed values, shorthands and logical properties

The registry (\ref format_css_registry "css-registry.md") says what a property's value is; this layer says what it *comes to* on an
element. It **computes** the value of every property of one element from the declarations that won the cascade, the style of the element it
inherits from and the environment; it **maps** logical properties to the physical ones they share a value with; and it **expands** a shorthand
into its longhands and writes a block's longhands back as the shortest shorthands, as CSSOM does. It sits on the property layer; the
cascade and selector matching are not here, they hand this layer their results; `var()` and the other substitution functions are read here (\ref format_css_variables "css-variables.md"). Back to \ref text_format_references
"Formats".

Include `<ghoti.io/text/css.h>` (`css/css_computed.h`, `css/css_element.h`, `css/css_logical.h`, `css/css_shorthand.h`).

## Quick start

A style is computed from a **declaration block** (the winners of the cascade, in ascending priority) and the style of the parent. Lengths become
pixels against the font size, a property nobody declares is inherited or initial, and a logical property is the physical one the element's
writing mode says.

```c
#include <ghoti.io/text/css.h>
#include <stdio.h>
#include <string.h>

typedef struct {
  const char * name;
  const char * value;
} declaration;

static GTEXT_CSS_Declaration_Block * block_of(const GTEXT_CSS_Registry * registry, const declaration * list, size_t count) {
  GTEXT_CSS_Declaration_Block * block = NULL;
  gtext_css_block_new(registry, NULL, &block);
  for (size_t i = 0; i < count; i++) {
    gtext_css_block_add_text(block, list[i].name, strlen(list[i].name), list[i].value, strlen(list[i].value), false, NULL, NULL, NULL);
  }
  return block;
}

static void show(const GTEXT_CSS_Registry * registry, const GTEXT_CSS_Computed_Style * style, const char * name) {
  const GTEXT_CSS_Value * value = gtext_css_computed_root(style, gtext_css_registry_find_property(registry, name, strlen(name)));
  char * text = NULL;
  size_t length = 0;
  gtext_css_serialize_value_buffer(value, NULL, &text, &length);
  printf("%s: %s\n", name, text);
  gtext_css_serialize_buffer_free(NULL, text);
}

/* A style is computed from the declarations that won the cascade and the style of the parent: lengths become pixels against the font size,
   a property nobody declares is inherited or initial, a logical property is the physical one the writing mode says. */
static void computed_quick_start(void) {
  GTEXT_CSS_Registry * registry = NULL;
  gtext_css_registry_new(NULL, &registry);
  GTEXT_CSS_Compute_Context * context = NULL;
  gtext_css_compute_context_new(registry, NULL, NULL, &context, NULL);

  const declaration parent_css[] = {{"font-size", "20px"}, {"color", "red"}};
  const declaration child_css[] = {{"width", "2em"}, {"margin-inline-start", "5px"}, {"border-style", "none"}, {"border-width", "3px"}};
  GTEXT_CSS_Declaration_Block * parent_block = block_of(registry, parent_css, 2);
  GTEXT_CSS_Declaration_Block * child_block = block_of(registry, child_css, 4);

  GTEXT_CSS_Computed_Style * parent = NULL;
  GTEXT_CSS_Computed_Style * child = NULL;
  gtext_css_compute_style(context, parent_block, NULL, NULL, &parent, NULL);
  gtext_css_compute_style(context, child_block, parent, NULL, &child, NULL);

  show(registry, child, "width");
  show(registry, child, "color");
  show(registry, child, "margin-left");
  show(registry, child, "border-top-width");

  gtext_css_computed_free(child);
  gtext_css_computed_free(parent);
  gtext_css_block_free(child_block);
  gtext_css_block_free(parent_block);
  gtext_css_compute_context_free(context);
  gtext_css_registry_free(registry);
}
```

prints

```
width: 40px
color: rgb(255, 0, 0)
margin-left: 5px
border-top-width: 3px
```

`width: 2em` is 40px because the parent's `font-size` is 20px; `color` was not declared and is inherited; `margin-inline-start` of a horizontal
left-to-right element is `margin-left`; a border width keeps its length in the computed value whatever `border-style` is (`medium` is 3px), and is 0 only as the resolved value of a border that is not drawn (Backgrounds 3: the used width is 0 under `none` and `hidden`).

## The tree and the environment

The library never owns or walks a tree except through a table of callbacks (`GTEXT_CSS_Element_Interface`, css_element.h): `parent`, a separate
`inheritance_parent`, names, classes, attributes, siblings and document order. A callback the table lacks and a computation needs is
`GTEXT_CSS_E_UNSUPPORTED` naming it (`gtext_css_element_callback_name()`); it is never worked around. Inheritance is its own callback because
it does not always follow the tree: an SVG `<use>` clone inherits from the `<use>`, and the elements of a shadow tree through the flat tree.

```c
#include <ghoti.io/text/css.h>
#include <stdio.h>
#include <string.h>

typedef struct node {
  const char * name;
  const struct node * parent;
  const struct node * inherits_from;
  const char * font_size;
  GTEXT_CSS_Declaration_Block * block;
} node;

static GTEXT_CSS_Element_Handle tree_parent(void * user, GTEXT_CSS_Element_Handle element) {
  (void)user;
  return ((const node *)element)->parent;
}

static GTEXT_CSS_Element_Handle inheritance_parent(void * user, GTEXT_CSS_Element_Handle element) {
  (void)user;
  return ((const node *)element)->inherits_from;
}

static GTEXT_CSS_Status declarations_of(void * user, GTEXT_CSS_Element_Handle element, const GTEXT_CSS_Declaration_Block ** block) {
  (void)user;
  *block = ((const node *)element)->block;
  return GTEXT_CSS_OK;
}

/* The tree and the inheritance are two things: a clone made for an SVG <use> sits in the shadow tree and inherits from the <use>, not from the
   element it was cloned from. The caller says both. */
static void computed_element(void) {
  GTEXT_CSS_Registry * registry = NULL;
  gtext_css_registry_new(NULL, &registry);
  GTEXT_CSS_Compute_Context * context = NULL;
  gtext_css_compute_context_new(registry, NULL, NULL, &context, NULL);

  node root = {"svg", NULL, NULL, "10px", NULL};
  node source = {"symbol", &root, &root, "40px", NULL};
  node use = {"use", &root, &root, "20px", NULL};
  node clone = {"symbol clone", &source, &use, NULL, NULL};
  node * all[] = {&root, &source, &use, &clone};
  for (size_t i = 0; i < 4; i++) {
    gtext_css_block_new(registry, NULL, &all[i]->block);
    if (all[i]->font_size) {
      gtext_css_block_add_text(all[i]->block, "font-size", 9, all[i]->font_size, strlen(all[i]->font_size), false, NULL, NULL, NULL);
    }
    gtext_css_block_add_text(all[i]->block, "width", 5, "2em", 3, false, NULL, NULL, NULL);
  }

  GTEXT_CSS_Element_Interface iface;
  memset(&iface, 0, sizeof iface);
  iface.size = sizeof iface;
  iface.parent = tree_parent;
  iface.inheritance_parent = inheritance_parent;
  GTEXT_CSS_Declaration_Source source_of = {NULL, declarations_of};

  for (size_t i = 0; i < 4; i++) {
    GTEXT_CSS_Computed_Style * style = NULL;
    gtext_css_compute_element(context, &iface, &source_of, all[i], &style, NULL);
    char * text = NULL;
    size_t length = 0;
    gtext_css_serialize_value_buffer(gtext_css_computed_root(style, gtext_css_registry_find_property(registry, "width", 5)), NULL, &text, &length);
    printf("%s: width %s\n", all[i]->name, text);
    gtext_css_serialize_buffer_free(NULL, text);
    gtext_css_computed_free(style);
  }
  for (size_t i = 0; i < 4; i++) {
    gtext_css_block_free(all[i]->block);
  }
  gtext_css_compute_context_free(context);
  gtext_css_registry_free(registry);
}
```

prints

```
svg: width 20px
symbol: width 80px
use: width 40px
symbol clone: width 40px
```

`gtext_css_compute_element()` follows the chain of inheritance parents from the root down, iteratively and in work linear in the depth, and
returns the style of the element asked for.

What a style depends on that no document says is the `GTEXT_CSS_Environment`: the viewport sizes (small, large and dynamic), what `medium` is, the
device pixel ratio, the color scheme, the language, the base URL, and optional callbacks for what only a font engine, a layout engine or a color
engine knows (`ex`, `ch`, `cap`, `ic` and their root forms, the `normal` line height, container query lengths, colors that need conversion).
Nothing reads the process, the clock or the network. A computation that needs a callback the environment lacks fails with
`GTEXT_CSS_E_UNSUPPORTED` naming the unit and returns **no** style, never part of one. The one exception is a color only the caller can resolve (a system color, `device-cmyk()`, a color in a custom space): it
stays as written, flagged `GTEXT_CSS_VFLAG_COLOR_UNRESOLVED`, unless the environment has a color callback to resolve it. `color-mix()`, relative colors, `alpha()` and
`contrast-color()` are computed here (\ref format_css_color_computation "css-color-computation.md").

A `currentcolor` inside a mix or a relative color stays the keyword in the computed value of every property but `color` (Color 5, 10.1 and 10.2: the computed value is the
function with its arguments computed individually). The *resolved* value that `getComputedStyle()` asks for is the used value (CSSOM, "Resolved Values"), in which
`currentcolor` is the element's color; a caller that resolves a value puts the element's color in its place in the text and then asks
`gtext_css_color_compute_text()` for the text the color computes to (`color(srgb 0 0.5 0.5)` for `color-mix(in srgb, rgb(0 255 0), blue)`).

**Colors in a filter.** Filter Effects 1 says "The values in a <filter-function> are computed as specified, with these exceptions: Omitted values are included and compute to their
defaults. drop-shadow() starts with the computed value of <color> followed by the computed value of the <length> values." and that to serialize one is to "serialize as per their individual
grammars, in the order the grammars are written in". The computed `drop-shadow()` is therefore the color first, wherever the author wrote it (`drop-shadow(1px 2px red)` is
`drop-shadow(red 1px 2px 0px)`), a missing color `currentcolor` (which "computes to itself", Color 4: `drop-shadow(1px 2px)` is `drop-shadow(currentcolor 1px 2px 0px)`) and a missing blur
radius `0px`. The color itself is the computed color of every property of this layer: the declared form, a named color as its lower-case keyword (`red`), a hex color, `rgb()`, `hsl()` and
`hwb()` as `rgb()` or `rgba()`, a mix or a `light-dark()` computed, `currentcolor` kept. Color 4 says the computed value of a named color "is the corresponding sRGB color", and this layer
keeps the keyword for every property (`color`, `fill`, `text-shadow` and the rest), so that a caller reading the style reads the author's color and the CSSOM layer's *resolved* value, which
is the used value ("The resolved value of a <color> is its used value"), is the one that writes `rgb(255, 0, 0)` for `red` and the element's color for `currentcolor`; it is what Chromium and
Firefox answer for `getComputedStyle()` (`drop-shadow(rgb(255, 0, 0) 1px 2px 0px)`), case by case. A caller that wants the used color from a style puts the element's color in place of
`currentcolor` and converts the text, as above.

**System colors.** A system color (`Canvas`, `AccentColor`, ...) or a deprecated one is the caller's: `resolve_color` of the environment is asked, and where there is none, or it returns false, the color stays as written and is flagged `GTEXT_CSS_VFLAG_COLOR_UNRESOLVED`, so a caller that resolves them in the scheme and the forced-colors mode it knows (a renderer with its own table) reads the keyword, the initial `color` (`canvastext`) included. With `system_color_palette` set in the environment the color is instead the one of a default light palette, written as `rgb()` in every place a color is computed (a system color alone, in a mix or a relative color, the initial `color`): Color 4 says the computed value of a system color is its color, and Chromium 156 and Firefox 158 both answer `rgb()`. The palette is the twelve values the two answer alike (`Canvas` 255 255 255, `CanvasText` 0 0 0, `LinkText`, `VisitedText`, `Field`, `FieldText`, `ButtonText`, `Mark`, `MarkText`, `HighlightText`, `SelectedItemText`, `AccentColorText`) and Firefox's for the seven they answer differently (`ButtonBorder`, `ButtonFace`, `ActiveText`, `GrayText`, `Highlight`, `SelectedItem`, `AccentColor`); a deprecated system color is the color of the modern one Color 4 names. The scheme is not read: a caller with a dark scheme gives `resolve_color`.


## How a value is computed

Every property of the pin has a **class** (`gtext_css_compute_class()`), taken from the sentence the pin gives for its computed value and held by a
gate (`make check-css-compute`): every property is classified, has an algorithm of its own, or is listed as unimplemented with a reason. The
properties that are inherited, and those of SVG 2's presentation attributes, may not be unimplemented. Fifteen are (`-webkit-box-align`, `-webkit-box-flex`,
`-webkit-box-ordinal-group`, `-webkit-box-orient`, `-webkit-box-pack`, `-webkit-user-select`, the eight `corner-*-shape` and `position-area`); none of them is
inherited or an SVG attribute. The required properties whose grammars the pin leaves unresolved (`fill` and `stroke` with `<paint>`, `voice-family` with
`<voice-family-name>`, `glyph-orientation-vertical` with a value the pin writes as prose) cannot be declared in the generated
registry, and compute under the grammar of a caller that registers one (`vector` does for `fill` and `stroke`). The speech properties are in the registry:
`voice-volume` computes to `silent`, or a keyword and a decibel offset that is not zero (an offset by itself is relative to the inherited level, and offsets
combine additively); a `voice-pitch` or `voice-range` that is a keyword by itself, or a frequency with `absolute`, computes, and a keyword with an offset
(a percentage, a frequency or semitones), or an offset by itself, needs the voice's frequency table and is `GTEXT_CSS_E_UNSUPPORTED` naming the property.

Some of the specifications' rules are easy to misread, and this layer follows the served drafts: an absolutely positioned or fixed box has `float: none`
("A position value of absolute or fixed blockifies the box, causes float to compute to none" - CSS Positioned Layout 3); blockification sets the outer
display type to `block` and keeps the inner one, except that "an inline block box (inline flow-root) is blockified, it becomes a block box (losing its flow-root
nature)" and "a layout-internal box is blockified, its inner display type converts to flow" (CSS Display 3, 2.7), so a floated `display: inline-block` is `block`
and a floated `display: table-cell` is `block`, `inline math` is `block math`; and `inherit` is the parent's computed value as it is ("the property's specified and
computed values are the inherited value" - CSS Cascade 5), so `border-top-style: none; border-top-width: inherit` has the parent's width, and a width of its own keeps its length as well (only the resolved value is 0 under `none`). `display: contents` on an SVG element other than a container that is rendered ("display: contents computes to display: none." - CSS Display 3, Appendix B),
needs the element, so a computation with no tree keeps it; `color-scheme: normal` is the page's scheme (the used scheme of the root, which every style of a chain carries; for a subtree computed without its ancestors, `GTEXT_CSS_Compute_Options::root_scheme`), the user agent default (light)
when the page declares none, and not the environment's preference (CSS Color Adjust 1, 2.3), so below a root that declares `dark` an element with `color-scheme: normal` takes the second argument of `light-dark()`; a `caret-color` whose second value is `auto` is the color alone; a `<ratio>` whose components are calculations that are numbers is the plain ratio (`aspect-ratio: sign(1rem - 1px) / 2` is `1 / 2`); `stroke-dasharray` is one comma separated list whichever way the dashes were written (SVG 2); a basic shape (`clip-path`, `shape-outside`, `offset-path`, `border-shape`) computes as Shapes 1, 3.2 and 3.3 say: "All <basic-shape-rect> functions compute to the equivalent inset() function" (`rect(0 1% auto 3em)` is `inset(0px 99% 0% 48px)`, `xywh()` likewise), "<position> serialization rules mean that keywords compute to percentages, and serialize in horizontal-vertical order" (`circle(at top 0% right 10%)` is `circle(at 90% 0%)`), "default values do not show up in the serialization" (a `closest-side` radius, the reference box that is the property's default, the default size of a `ray()`, the defaults of an arc of `shape()`), the angle of a `ray()` is in degrees, equal offsets of an `inset()` are one, and the lengths of every function are absolute; the data of a `path()` is left as written; a gradient is written without its defaults (Images 3 and 4: `to bottom` and the half turn, `in srgb`, the size `farthest-corner`, a centered position, `from 0deg`, a shape that its lengths or a lone extent imply), with percentage positions and a stop of two positions as two stops; a filter function has its omitted arguments (Filter Effects 1, 6.2: "Omitted values are included and compute to their defaults."), percentages as numbers and amounts clamped, and `drop-shadow()` its `currentcolor` and `0px` blur; `word-spacing: normal` computes to
`0px`, and a zero `letter-spacing` to `normal`, as the pinned tests expect; and a bare `font-style: oblique` stays `oblique` ("the keyword specified, plus angle in degrees if
specified").

The mixes and the easing functions follow their drafts' serialization. `dynamic-range-limit-mix()` is written with `standard`, `constrained` and `no-limit` in that
order, the percentages normalized to sum to 100% and a limit at 0% left out (a mix that is all of one limit is that limit; CSS Color HDR 1, 3.3). `palette-mix()`
writes the percentages that were omitted (they share what the written ones leave, CSS Values 5, 6.1), leaves out the interpolation method when it is the default
`in oklab`, and leaves out the percentages when the shares are equal; percentages that are all written are kept as written. `step-start` and `step-end` are
`steps(1, start)` and `steps(1)`, a step position of `end` or `jump-end` is not written, and a count below the least the position allows (1, or 2 for `jump-none`)
is that least (CSS Easing 2, 2.3.1). `linear()` turns a control point with two input progress values into two points and puts the positions in ascending order
(2.1.1); a position that was not written is not filled in. `text-justify: distribute` is `inter-character`, `container-type` takes `anchored`, and the keywords
`auto` and `match-element` of `view-transition-name` are written in lower case.

**`anchor()` and `anchor-size()`** (Anchor Positioning 1, "Resolution of anchor()" and "Resolution of anchor-size()"). "An anchor() function is a resolvable anchor function only if all the following conditions are true: It's applied to an absolutely positioned box. If its `<anchor-side>` specifies a physical keyword, it's specified in an inset property applicable to that axis. There is a target anchor element for the box it's used on, and the `<anchor-name>` value specified in the function. If any of these conditions are false, the anchor() function computes to its specified fallback value. If no fallback value is specified, it makes the declaration referencing it invalid at computed-value time." (for `anchor-size()` the first and the last). The computed layer decides the conditions that are facts of the computed style of the box: the box is absolutely positioned when its `position` is `absolute` or `fixed`; a physical side (`top`, `bottom`, `left`, `right`) is in the property of its axis (`left` and `right` of the horizontal one, a logical inset property by the box's `writing-mode`); and a function with no `<anchor-name>` is for the default anchor element, which `position-anchor` gives (`none` is none, and `normal` "behaves as none" when `position-area` is `none`; both are computed ahead of every property an anchor function is valid in, `tools/css/compute_order.tsv`). A function that cannot be resolved is its fallback, computed as any other length (`2em` is `20px` at 10px, and a calculation holding the function is rebuilt with the fallback in its place) or, with none, makes the declaration invalid at computed-value time (the inherited or the initial value, as `unset`). A function that may still be resolved is kept as it was written: whether an anchor of a given name exists, and whether the implicit anchor element that a host language defines (and `auto`, `match-parent` or a name as `position-anchor`) is acceptable, are facts of the tree and of the boxes that only a layout knows, and so is the resolved value of the properties they decide (`left`, `top`, the sizes and the margins), which the layout interface gives (`GTEXT_CSSOM_ORIGIN_ABSENT_LAYOUT` when it does not).

A unit is written in lower case in a computed value as in a specified one (Values 4, 6.2: "Units are ASCII case-insensitive and serialize as lowercase, for example 1Q serializes
as 1q"; `1Hz` is `1hz`), except `dB`, the unit of the `<decibel>` of `voice-volume`, which keeps the capital Speech 1 gives it; `st`, the unit of the `<semitones>` of `voice-pitch`,
is lower case. A keyword the grammar names is written in lower case whatever case it was written in, and a name the author chose keeps its case. A `random()` is written with its key
simplified (Values 5, 9.4.1: `element-scoped ua-width-1` for the key of the first `random()` of `width` that has none).

| Class | What it does |
|---|---|
| identity | the computed value is the specified value |
| by type | each value type computes as Values 4 says: absolute lengths to `px`, font-relative lengths against the element's computed `font-size` (`rem` against the root's), viewport lengths against the environment, angles to `deg`, times to `s`, frequencies to `Hz`, resolutions to `dppx`; percentages kept; math functions simplified and clamped to their slot; `light-dark()` resolved from the color scheme; `currentcolor` kept; relative URLs resolved against the base URL; lists item by item |
| algorithm | the property's own: `font-size` keywords, `larger` and `smaller`, `bolder` and `lighter`, `line-height`, border widths under `none` and `hidden`, blockification of `display`, `content`, `text-decoration` and the others the specification writes as prose |
| unimplemented | `GTEXT_CSS_E_UNSUPPORTED` naming the property when a declaration needs it computed |

`initial`, `inherit` and `unset` are applied here, and `all` is a declaration at its place in the block (a later declaration of a property beats
it, an earlier one does not; it spares `direction`, `unicode-bidi` and the custom properties). `revert` and `revert-layer` are results of the
cascade and are refused as inputs. A value that holds `var()`, `env()`, `attr()`, `if()` or another substitution function is **pending**, and is substituted here:
\ref format_css_variables "css-variables.md" says how.
`sibling-index()` and `sibling-count()` are answered by the element tree and are `GTEXT_CSS_E_UNSUPPORTED` naming the callback. `!important` is the cascade's: the
block is in ascending priority and the importance of a declaration is not looked at, so the last declaration of a property wins whatever it says.

Properties are computed in a fixed order (`writing-mode`, `direction`, `text-orientation`, the font properties, `font-size`, `line-height`, the border
styles, `position`, `float`, `display`, then the rest), and a property reads only what is above it or the parent's style. A computed value is an
immutable, reference-counted `GTEXT_CSS_Value_Set`: a style holds one pointer for every property of the registry, what it inherits is the very set
of the parent, so a long chain of inheritance shares what it inherits and a value outlives the style that made it while anyone retains it.

## Logical properties

The pin puts 128 properties in 20 logical groups (`margin`, `border-width`, `inset`, `size`, `overflow`, `border-radius` ...). Members of a group
share a computed value: "determined by cascading the declarations of both properties together as one" (Logical Properties 1), so of the
declarations that map to one physical slot the last in the block wins. The map is a function of the element's computed `writing-mode`,
`direction` and `text-orientation` (css_logical.h: `gtext_css_logical_map()`, `gtext_css_logical_slot()`, `gtext_css_logical_sharers()`), and the cascade
layer calls it to decide the winners before computing.

## Shorthands

A shorthand added to a declaration block is **expanded** into its longhands, and the properties it resets (`font` sets `font-kerning`). The value
is split into each longhand's own text, which that longhand parses with its own grammar, so a longhand gets exactly the typed value that writing
it would have given. How a shorthand is split is its **kind** (`gtext_css_shorthand_kind()`): `{1,4}` boxes, pairs, components in any order,
comma separated layers, one value copied to every longhand, and the shorthands with algorithms of their own: `border-radius`, `font`, `flex`,
the grid lines, `grid-template` and `grid`, `offset`, `text-align`, `font-synthesis`, and keyword shorthands such as `white-space: pre`. A
shorthand that holds `var()` sets every longhand to a pending value; a CSS-wide keyword sets every longhand to it. A caller may register a
shorthand with a **hook** that does the splitting. A shorthand of the pin that has no rule is `GTEXT_CSS_E_UNSUPPORTED` naming it.

A block is written back as **CSSOM** says: when all of a shorthand's longhands are present with equal importance and none is pending, the shorthand
is written in its shortest form, leaving out the components that are their initial value, and the longhands are not written again.

```c
#include <ghoti.io/text/css.h>
#include <stdio.h>
#include <string.h>

/* A shorthand is declared once and stored as its longhands; the block writes it back as the shortest shorthand its longhands make. */
static void shorthand_quick_start(void) {
  GTEXT_CSS_Registry * registry = NULL;
  gtext_css_registry_new(NULL, &registry);
  GTEXT_CSS_Declaration_Block * block = NULL;
  gtext_css_block_new(registry, NULL, &block);

  const char * declarations[][2] = {{"margin", "1px 2px"}, {"border", "red solid 2px"}, {"margin-top", "5px"}, {"flex", "2"}};
  for (size_t i = 0; i < sizeof declarations / sizeof declarations[0]; i++) {
    gtext_css_block_add_text(block, declarations[i][0], strlen(declarations[i][0]), declarations[i][1], strlen(declarations[i][1]), false, NULL, NULL, NULL);
  }
  printf("%zu longhands\n", gtext_css_block_count(block));

  char * text = NULL;
  size_t length = 0;
  gtext_css_block_serialize_buffer(block, &text, &length);
  printf("%s\n", text);
  gtext_css_serialize_buffer_free(NULL, text);

  const char * asked[] = {"margin", "margin-right", "border-top-style", "grid"};
  for (size_t i = 0; i < sizeof asked / sizeof asked[0]; i++) {
    gtext_css_block_get_property_value(block, gtext_css_registry_find_property(registry, asked[i], strlen(asked[i])), &text, &length, NULL);
    printf("%s -> \"%s\"\n", asked[i], text);
    gtext_css_serialize_buffer_free(NULL, text);
  }
  gtext_css_block_free(block);
  gtext_css_registry_free(registry);
}
```

prints

```
25 longhands
margin: 5px 2px 1px; border: 2px solid red; flex: 2 1 0%;
margin -> "5px 2px 1px"
margin-right -> "2px"
border-top-style -> "solid"
grid -> ""
```

`margin-top: 5px` came after `margin: 1px 2px`, and the four sides still make one `margin`. `border-top-style` alone has a value; `grid` has none in
this block, so its value is the empty string, as CSSOM answers.

## Limits

The depth of an element chain, the length of a list and the number of nodes of one computed value are limits (`GTEXT_CSS_Compute_Options`), each with
its own status; so are a block's declarations and the bytes its text may take (`GTEXT_CSS_Declaration_Options`). Nothing recurses in the library's
code, every allocation goes through the allocator the caller gave (a failure is `GTEXT_CSS_E_OOM` with nothing returned and nothing left behind), a
context is immutable and may be shared by threads that each compute their own styles, and a style may be read by any number of threads.

## What this layer does not do

It does not match selectors or run the cascade (the cascade layer does, and hands this one the winning declarations); it does not convert colors, lay anything out or compute used values.
