@page format_css_typed Typed OM: numeric and keyword values

# CSS Typed OM: the numeric and the keyword values

Header: `css_typed.h`.

CSS Typed OM Level 1 (pinned by `tools/css/HOUDINI_SHA256`) represents a CSS value as an object instead of a string. This part of the library is the numeric and the keyword values and their
arithmetic: `CSSKeywordValue`, `CSSUnitValue` and the `CSSMathValue` family (`CSSMathSum`, `CSSMathProduct`, `CSSMathNegate`, `CSSMathInvert`, `CSSMathMin`, `CSSMathMax`, `CSSMathClamp`), with the
methods of `CSSNumericValue` (`add`, `sub`, `mul`, `div`, `min`, `max`, `equals`, `to`, `toSum`, `type`, `parse`). The interfaces are a C object model with the shape of Web IDL, not a script
binding: a method that throws in the specification returns a status, and `gtext_typed_error_name()` says which error a binding throws (`TypeError`, `RangeError`, `SyntaxError`).

# The objects

A value is a retained object that holds the values it was made of. A unit value has a number and a unit; the unit is one of the CSS units whose type is a base type of the draft (length, angle,
time, frequency, resolution, flex), `number` or `percent`, kept in lower case (the pinned page cssUnitValue.html and Chromium 156 answer `q` and `hz`; Firefox 158 has no Typed OM). A math value
holds its operands and was made only if their types combine: a sum, a minimum, a maximum and a clamp need types that add, a product multiplies them.

| Call | The specification |
|---|---|
| `gtext_typed_keyword_new()`, `gtext_typed_unit_new()`, `gtext_typed_math_new()` | The constructors. An empty keyword and a unit with no type are a `TypeError`; no arguments to a sum, product, minimum or maximum a `SyntaxError`. |
| `gtext_typed_numeric_op()` | `add()`, `sub()`, `mul()`, `div()`, `min()` and `max()`: values of one unit fold left to right (so the result is the same floating-point number on every host), anything else is the math value if the types combine. |
| `gtext_typed_numeric_equals()` | `equals()`: the same interface and the same values in the same order. |
| `gtext_typed_numeric_type()` | `type()`: the power of each base type and the percent hint. |
| `gtext_typed_numeric_to()`, `gtext_typed_numeric_to_sum()` | `to()` and `toSum()`, through the sum value of the draft; a conversion is made through the canonical unit. |
| `gtext_typed_to_string()` | The serialization: `42px`, `50%`, `calc(1px + 2em)`, `min(1px, 2em)`; a negate in a sum is a subtraction and an invert in a product a division. |
| `gtext_typed_numeric_parse()` | `CSSNumericValue.parse()` for a number, a percentage or a dimension, and for `calc()`, `min()`, `max()` and `clamp()` (the simplified calculation of the math parser, as objects). |
| `gtext_typed_reify()` | "Reify a value" for a declaration (see below). |
| `gtext_typed_style_new()`, `gtext_typed_style_property()` | A plain `CSSStyleValue`: the serialization of a value and its associated property. |
| `gtext_typed_string_new()`, `gtext_typed_unparsed_new()`, `gtext_typed_varref_new()` and their accessors | `CSSUnparsedValue` (a list of string fragments and variable references, with the indexed getter and setter) and `CSSVariableReferenceValue` (`variable`, `fallback`). |
| `gtext_typed_unparsed_from_text()` | "Reify a list of component values": every `var()` at any depth is a reference with its fallback reified the same way, the rest are strings. |
| `gtext_typed_reify_all()`, `gtext_typed_list_free()` | The iterations of a list-valued longhand, one value for each item of its top-level comma list (`getAll()`). |
| `gtext_typed_parse()` | `CSSStyleValue.parse()` and `parseAll()`: "parse a CSSStyleValue". |
| `gtext_typed_translate_new()`, `_rotate_new()`, `_rotate3d_new()`, `_scale_new()`, `_skew_new()`, `_perspective_new()`, `_matrix_new()`, `gtext_typed_transform_new()` and their accessors, `gtext_typed_to_matrix()` | `CSSTransformValue` and the `CSSTransformComponent`s with the draft's constructors and checks, `is2D`, `toMatrix()` and the serialization. |
| `gtext_typed_color_new()`, `gtext_typed_color_function_new()`, `gtext_typed_color_parse()` and their accessors | `CSSColorValue` and its subclasses (`CSSRGB`, `CSSHSL`, `CSSHWB`, `CSSLab`, `CSSLCH`, `CSSOKLab`, `CSSOKLCH`, `CSSColor`): the draft's rectification of the channels, `CSSColorValue.parse()`. |
| `gtext_typed_map_get()`, `_get_all()`, `_has()`, `_size()`, `_key_at()`, `_set()`, `_append()`, `_delete()`, `_clear()` | The `StylePropertyMap` of a declaration (`Element.attributeStyleMap` is the map of the element's inline declaration, `CSSStyleRule.styleMap` of the rule's `style`). |
| `gtext_typed_computed_get()`, `_get_all()`, `_has()`, `_keys()` | `Element.computedStyleMap()`: the map of the computed values of an element, over the computed declaration of `gtext_cssom_computed_style()`. |
| `gtext_typed_numeric_matches()` | "`CSSNumericValue` match": whether a value matches `<length>`, `<angle>`, `<percentage>`, `<number>`... |
| `gtext_typed_image_new()` | A `CSSImageValue`: opaque, the serialization of the `<image>` ("reify an image" and "reify a url"). |

# Reifying a declaration

`gtext_typed_reify()` takes a property and the value the library parsed for it (a `GTEXT_CSS_Property_Value`) and makes the object the draft's "Property-specific Rules" name. The rules are the
draft's own sentences, read by `tools/css/gen-typed-reify.py` into the table `src/css/typed_reify_rules.h` (the properties the draft gives a body of rules); the table is checked against the pinned draft, so a sentence the
reader does not understand stops the build of the table rather than being skipped. A CSS-wide keyword is a keyword value for every property, a numeric value is a unit value (or a math value for a
calculation) and `currentcolor` is a keyword. A property of the draft's list with no body of its own has no rule (the list gives a run of names one body only where it says "Same as" or has the body under the name): it, and a property the list does not have, is reified by its value, a keyword as a keyword, a number, a percentage or a dimension as a numeric value, an `<image>` or a `url()` as a `CSSImageValue`. A value whose rule says "otherwise a CSSStyleValue", or that no class holds, is a plain `CSSStyleValue`. A logical longhand (`margin-block-start`) is a longhand; a shorthand is a `CSSStyleValue` of its whole text. For a computed value an absolute
length is in the canonical unit of its type. `background-repeat: repeat repeat` is the keyword `repeat`, the draft's "the same keyword repeated twice"; one length of `background-size` is that length (the height it leaves out is `auto`), and `ex-height` in `font-size-adjust`, the metric a value has when it names none, is left out of it.

# Unparsed values and `parse()`

A value with a `var()` in it is a `CSSUnparsedValue` whatever the property, and so is the specified value of a custom property. Its serialization is the fragments in order. Where the
draft's text and the pinned web-platform-tests page `cssUnparsedValue.html` (and Chromium 156) differ, the page is followed, for reasons the draft's own text gives: two strings in a row, or a string
and a reference that would run together, are kept apart by the empty comment the serializer writes between tokens (`lem/**/on/**/ade`; the draft would join three tokens into one), and a
reference writes `var(--a,fallback)` with no space after the comma (the fallbacks of the draft's own example begin with a space already). A reference that holds the value that holds it is refused
(`TypeError`): the draft says nothing, the pinned crash test asks that it does not crash, and a cycle could be neither written nor released.

`gtext_typed_parse()` lower-cases a name that is not a custom property name, refuses a name the registry does not know, a value the property does not take and an empty value of a custom property
(`TypeError`, as the pinned `parse-invalid.html` has it), checks a registered custom property's value against its syntax, and reifies each iteration. A shorthand is one plain `CSSStyleValue`
(the draft's rules name longhands); a longhand that takes a comma list is one value for each item for `parseAll()` and the first item for `parse()`.

# Images and positions

An `<image>` (a `url()`, a gradient, `image-set()`...) is a `CSSImageValue`, which the draft makes opaque; a relative url is not resolved ("at some currently-unspecified point during value
computation"). A `<position>` is a plain `CSSStyleValue`: the draft's changes say "Dropped CSSPositionValue from this level".

# Transforms

The value of `transform` is a `CSSTransformValue` of components ("reify a `<transform-list>`"; the draft's property list has no rule for `transform`, which the pinned `transform.html` and
`transformvalue-normalization.tentative.html` expect to be one). The components are the draft's constructors and checks (`translate()` takes `<length-percentage>`, `z` and `perspective()` a `<length>`,
the rotation axis and the scale `<number>`s), with `is2D` as a switch that a skew and a perspective ignore. `toMatrix()` is the matrix of css-transforms-1 in `DOMMatrix` order, flattened when `is2D` is
true; a length that is not in a unit compatible with `px` is a `TypeError`. A zero rotation axis is no rotation, and a perspective distance under 1px is 1px (css-transforms-2). The serialization is the
draft's, except that `rotate3d()` has a space before the angle as in every other list (the draft's text has none; the pinned `cssTransformValue.tentative.html` has one). A calculation that the math objects
have no class for (`sibling-index()`) makes the whole value a plain `CSSStyleValue`.

# Colors

The properties' own values of type `<color>` are plain `CSSStyleValue`s in this level (the draft's rules for `color` and `background-color` say so, and the pinned pages `color.html` and
`background-color.html` mark `<color>` unsupported), `currentcolor` excepted. The color classes are what a script builds, and what `CSSColorValue.parse()` returns. A channel is rectified as the draft says
(a number is 100 times its value as a percentage for a `CSSColorRGBComp` and a `CSSColorPercent`, a number for a `CSSColorNumber`, degrees for a `CSSColorAngle`; `none` is the one keyword, in any case);
a channel of the wrong type is a `SyntaxError`, also for an angle, where the draft's last step says `TypeError` and the pinned pages say `SyntaxError`, and the hue of a `CSSHWB` is a `CSSNumericValue` by
its IDL, so a number or a string there is a `TypeError`. The draft has no stringifiers for the classes ("Issue: TODO add stringifiers"): they are written as the function with the channels separated by
spaces and the alpha after a slash, left out at 100%. Parsing reifies `rgb()`, a hex color, a named color and `transparent` as `CSSRGB` (the channels as written, the alpha as a percentage), `hsl()`, `hwb()`,
`lab()`, `lch()`, `oklab()` and `oklch()` as their class (a hue written as a number is degrees), `color()` as `CSSColor`, the other keywords as a keyword value in lower case, and a color with no class
(`color-mix()`, a relative color, a custom color space) as a plain `CSSStyleValue`.

# The property maps

A `StylePropertyMap` has no state: it is the declaration, and every call reads or writes it, so a `set()` is one change with the events of `setProperty()`. A value is read as the declaration writes it
(`getPropertyValue()`) and reified as `parse()` does, so `get()` of a property is what `parse()` of its text would give; a shorthand is there when it is written out whole, and is a plain `CSSStyleValue`;
a partly set one is not. `set()` and `append()` follow the draft's "create an internal representation": a value is written as its serialization and checked by parsing it for the property, a unit value
that the grammar refuses for its range is written as a `calc()` of itself, and a plain `CSSStyleValue` is valid for its own property only. A property is list-valued when its grammar has a `#` outside any
bracket; two or more strings with a `var()` among them are refused as two unparsed values are. the entries are in the order of the declaration, as the pinned `iterable.tentative.html` has it (the draft says sorted), and a shorthand's longhands are its entries.

## Values set as objects, and the properties no class holds

A longhand that `set()` or `append()` wrote from objects only (no strings, no plain `CSSStyleValue`) is kept as the objects have it: `set('opacity', CSS.percent(3.14))` writes `3.14%`, where a
string is parsed and written in the canonical form of the specified value (`0.0314`), and the value is reified as that object again. Text written by anything else (a style sheet, `setProperty()`,
a string given to `set()`) replaces that. Both browsers' only Typed OM, Chromium's, keeps some properties as values of more than one part, which no Typed OM class holds, and the draft gives them
no rule; so, unless set as an object, `column-rule-*`, `row-rule-*`, `border-image-repeat` and `paint-order` are a `CSSStyleValue` of their whole text, `grid-row-start` and its three siblings are
one unless the value is an identifier, and `anchor-scope`, `text-shadow`, `will-change` and the other lists whose items no class holds are one value of the whole list. The computed values of
`column-rule-*`, `row-rule-*`, `border-image-repeat` and (unless an identifier) the grid lines are `CSSStyleValue`s too.

A system font (`font: caption`) has no longhands the library can give, so `set()`, like `setProperty()` and a parsed list, keeps the declaration as written.

# The computed map

`computedStyleMap()` is read over the computed declaration of `gtext_cssom_computed_style()`, so it is live as that is. Its values are the computed values, which the draft distinguishes from the resolved A property the object model has no class for is a `CSSStyleValue` of the computed value's text: `currentcolor` stays `currentcolor` there, where `getComputedStyle()` gives the used color.
values of `getComputedStyle()`: a `width` of `50%` is `CSS.percent(50)`, and a computed absolute length is in the canonical unit of its type. Its entries are the longhands the library computes in
increasing order with the vendor-prefixed names after the standard ones, then the custom properties that have a value in increasing code-point order; a shorthand is also there, as a plain `CSSStyleValue` of
the text the declaration reads from the computed longhands. An element with no style (disconnected, not rendered) has no entries.

# Where the pinned pages and the library differ

The scoring interpreter runs the pinned `css-typed-om` pages; each failure that is not a defect is listed with the sentence that decides it in `tools/conformance/CSS_CSSOM_SCRIPT_SERVED`.
