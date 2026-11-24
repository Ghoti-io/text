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

# Reifying a declaration

`gtext_typed_reify()` takes a property and the value the library parsed for it (a `GTEXT_CSS_Property_Value`) and makes the object the draft's "Property-specific Rules" name. The rules are the
draft's own sentences, read by `tools/css/gen-typed-reify.py` into the table `src/css/typed_reify_rules.h` (419 properties); the table is checked against the pinned draft, so a sentence the
reader does not understand stops the build of the table rather than being skipped. A CSS-wide keyword is a keyword value for every property, a numeric value is a unit value (or a math value for a
calculation), a property with no rule, or a value whose rule says "otherwise a CSSStyleValue", is a plain `CSSStyleValue`, and `currentcolor` is a keyword. For a computed value an absolute
length is in the canonical unit of its type. A rule's "otherwise reify a numeric value" gives a plain `CSSStyleValue` for a keyword (`vertical-align: middle`, as the pinned `vertical-align.html` expects), and `background-repeat: repeat repeat` is the keyword `repeat`, the draft's "the same keyword repeated twice". A comma-separated list, and the kinds of object that are not here yet, answer
`GTEXT_CSS_E_UNSUPPORTED`.

# What is not here yet

`CSSStyleValue.parse()`, the property maps, `computedStyleMap()`, the transform, color, image and unparsed values, and the scoring of the pinned pages are the later stages of the Typed OM work.
