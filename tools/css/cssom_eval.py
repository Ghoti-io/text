# SPDX-License-Identifier: LGPL-3.0-only
#
# Copyright (C) 2026 Corey Pennycuff
#
# This file is part of Ghoti.io Text.
#
# Ghoti.io Text is free software: you can redistribute it and/or modify it
# under the terms of the GNU Lesser General Public License version 3 as
# published by the Free Software Foundation.
#
# Ghoti.io Text is distributed in the hope that it will be useful, but WITHOUT
# ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
# FITNESS FOR A PARTICULAR PURPOSE.  See the GNU Lesser General Public License
# for more details.
#
# You should have received a copy of the GNU Lesser General Public License
# along with this program.  If not, see <https://www.gnu.org/licenses/>.
"""The evaluator of the scoring interpreter: a page's script, run offline over a total subset of JavaScript, becomes a flat program.

    evaluate_page(rel, html) -> PageResult | None

The evaluator never touches the library and has no host object of its own. It runs the page's inline scripts in document order over the grammar of tools/css/cssom_js.py, with
the harness (`test`, `setup`, `add_cleanup`, the `assert_*` family) modeled, and writes down what the page does to the *document*: ops (tools/conformance/css_cssom_script_suite.c
says what each does) in the order the page runs them, with every loop unrolled, every function inlined, every template literal, string method and array literal folded to a
constant. A value that only the library can give (`getComputedStyle(x).color`) is a **register** (``Rt``): it can be asserted on, compared with ``===``, and nothing else; any
other use of it (arithmetic, a branch, a string method) raises ``Unmodeled('computed-value-expression')``, because folding it would be a guess. Strings have the methods the runner performs
(``smeth``), numbers its arithmetic, and a feature value map its ``fm`` ops.

**Control flow that depends on the library.** A loop over a list the library counts, an `if` that leaves something behind, a string the page takes apart with a function of its own, need the
value itself. It is a line of tools/conformance/CSS_CSSOM_SCRIPT_REVEALS (``Interp.reveal``), and the op ``expect`` fails the test when the runner, or a browser in the replay, has another
value. Without a line the construct is not modeled. An `if (!CSS.supports(..)) return;` needs no line: the rest of the function is written under the guard.

**Total.** Anything outside the subset raises ``Unmodeled(construct)``; a test whose body raises it is listed with that construct as its reason and contributes no ops, and the
tests after it are listed too when it could have changed the document (``unmodeled:shared-state``); a statement of the *top level* that raises it makes the page unread
(``evaluate_page`` returns None and the page keeps the reasons of tools/css/extract-wpt-cssom.py), because then the set of tests is not known. A step limit makes a runaway
loop a construct too (``step-limit``). Nothing is guessed and nothing is dropped.

**Promises and time.** A `promise_test` is run, after the script that made it, over a virtual event loop (``Loop``): promises, ``then``/``catch``/``finally``, ``Promise.all``/``race``, ``async`` functions
and ``await`` follow the specification's job order (an async function's body runs in a thread of its own that is handed control at each ``await``, so only one thing runs at a time). What the loop
cannot know is whether time passing makes something happen, since that is a fact of the library: a *wait* (a frame, a timer, an EventWatcher's ``wait_for``, a once listener) is a promise that only the
runner can end, and when the microtasks are done one *turn* ends it by writing the op that lets time pass (``frame``, ``advance``, ``ewait``, ``ewaito``); what the page does next is the ops that follow, and a
wait that does not end in time fails the test at run time. Two waits that could end in either order (an event and a frame, two timers) would need the program to branch on a fact of the library, so they are
``Unmodeled('concurrent-waits')``. An event listener is modeled in the two forms that need no branch: an EventWatcher, and a handler that only calls ``assert_unreached``. The runner owns the document timeline
(frames of 16 ms) and the events the tracker owes (the events of CSS transitions and CSS animations are watched alike; the playback events of an Animation, `finish` and `cancel`, are not).

**The Animation of a CSS animation or transition.** What a page does to one (`play()`, `pause()`, `finish()`, `cancel()`, `reverse()`, `updatePlaybackRate()`, `persist()`, `currentTime =`, `startTime =`, `playbackRate =`)
is an op the runner does to the Animation of the model (``am``, ``asetv``); a failure is the exception the status names, which `assert_throws_dom` and `assert_throws_js` take. `ready` and `finished` are *promises of
generations* (``HostPromise``): reading one is the generation the Animation has now (``pgen``), an `await` of one is a wait the runner ends by letting frames pass until that generation has settled (``pwait``;
the test fails if it was rejected), `promise_rejects_dom` and `try { await p; assert_unreached() } catch (e) { ... }` expect the rejection, and two reads are the same promise object when the generation is the same.
The times of the document timeline are numbers a page may do arithmetic on (``calc``); a computed `margin-left` that a page reads with `parseFloat` is one too (``pfloat``).

Test counts: a page's tests are the `test()` calls its script makes, counted as it runs (so a loop is unrolled and a function called twice is two tests). ``PageResult.static_calls``
is the count of `test(` call sites in the source, the second method of the census; the two differ only for a page that makes tests in a loop or a function, and the page record of the
browsers (tools/oracle/css_page_record.py) is the third: the gate requires all of the names the evaluator gives to be the names the harness reported.
"""
import collections
import html.parser
import json
import math
import os
import re
import sys
import threading

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import cssom_js as J   # noqa: E402

STEP_LIMIT = 400000
MAX_OPS = 200000
MAX_STRING = 1 << 20


REVEALS_PATH = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'conformance', 'CSS_CSSOM_SCRIPT_REVEALS')


def load_reveals(path=None):
    """The table of tools/conformance/CSS_CSSOM_SCRIPT_REVEALS: {page: {test: [(mode, value)]}}, in the order the page's control flow asks. A line is page, test index, mode, value and an
    optional count (the same answer that many times)."""
    out = {}
    try:
        data = open(path or REVEALS_PATH, encoding='utf-8').read()
    except FileNotFoundError:
        return out
    for n, line in enumerate(data.split('\n'), 1):
        if not line or line.startswith('#'):
            continue
        f = line.split('\t')
        if len(f) not in (4, 5) or not re.fullmatch(r'=|round:\d', f[2]) or f[3][:2] not in ('s:', 'n:', 'b:'):
            raise ValueError('CSS_CSSOM_SCRIPT_REVEALS line %d is malformed' % n)
        value = f[3][2:]
        value = value if f[3][0] == 's' else float(value) if f[3][0] == 'n' else value == 'true'
        out.setdefault(f[0], {}).setdefault(f[1], []).extend([(f[2], value)] * (int(f[4]) if len(f) == 5 else 1))
    return out


class Unmodeled(Exception):
    def __init__(self, construct):
        Exception.__init__(self, construct)
        self.construct = construct


class JSThrow(Exception):
    def __init__(self, value, kind='Error'):
        Exception.__init__(self, str(value))
        self.value = value
        self.kind = kind


class AssertFail(JSThrow):
    pass


class BreakSignal(Exception):
    pass


NATIVE_HELPERS = frozenset(('assert_style_value_equals', 'assert_style_value_array_equals', 'assert_style_value_array_unordered_equals', 'assert_numeric_type_equals', 'assert_color_channel_approx_equals',
                            'assert_matrix_approx_equals'))


class TryRethrow(Exception):
    pass


class ContinueSignal(Exception):
    pass


class ReturnSignal(Exception):
    def __init__(self, value):
        Exception.__init__(self)
        self.value = value


class Undef:
    def __repr__(self):
        return 'undefined'

    def __bool__(self):
        return False


UNDEF = Undef()


class JArr(list):
    pass


class JObj(dict):
    pass


class Func:
    def __init__(self, node, scope, name=None):
        self.node = node
        self.scope = scope
        self.name = name or node[5]
        self.props = JObj()


class Native:
    def __init__(self, fn, name=''):
        self.fn = fn
        self.name = name


class Rt:
    """A value only the library can give: a register of the runner. ``kind``: s (string), n (number), b (boolean), sn (string or null), any."""
    __slots__ = ('reg', 'kind', 'time', 'lit', 'count', 'made', 'cls', 'known', 'dirty')

    def __init__(self, reg, kind, time=False, lit=None, count=None, made=False, cls=None, known=None):
        self.cls = cls   # the class a constructor or a factory made (`new CSSUnitValue(...)`, `CSS.px(...)`), which `instanceof` is answered from
        self.known = known   # what the page wrote of it that it can read back while no one changes it: {'value': 1.0, 'unit': 'px'} of a unit value, {'value': 'auto'} of a keyword
        self.dirty = False
        self.made = made   # a Typed OM object a constructor made: it is an object, never undefined or null
        self.count = count   # a Typed OM list made by `new CSSTransformValue([...])` or `new CSSUnparsedValue([...])` from an array the page wrote: how many items it has, which `for ... of` needs
        self.reg = reg
        self.kind = kind
        self.time = time   # a time of the document timeline (``tlnow``): a number that the page may add to and subtract from (``calc``), because a time the runner reads is the one number the model gives
        self.lit = lit   # a string made by ``scat``: the text of its constant parts, which the page's own `url(` check (``sanitizeUrls``) can be answered from; None for any other register   # a time of the document timeline (``tlnow``): a number that the page may add to and subtract from (``calc``), because a time the runner reads is the one number the model gives


class JSet:
    """`new Set(...)`: an insertion-ordered collection of values that are the page's own (strings, numbers, booleans); a value only the library knows is not a member the evaluator can compare."""
    def __init__(self, items=()):
        self.items = []
        for x in items:
            self.add(x)

    def find(self, v):
        if isinstance(v, Rt) or isinstance(v, Host):
            raise Unmodeled('js-set-member')
        for i, x in enumerate(self.items):
            if same_value(x, v):
                return i
        return -1

    def add(self, v):
        if self.find(v) < 0:
            self.items.append(v)


class Regex:
    def __init__(self, text):
        m = re.match(r'/(.*)/([a-z]*)$', text, re.S)
        self.source, self.flags = m.group(1), m.group(2)
        flags = 0
        if 'i' in self.flags:
            flags |= re.I
        if 's' in self.flags:
            flags |= re.S
        if 'm' in self.flags:
            flags |= re.M
        if re.search(r'\(\?<[=!]|\\p\{|\\u\{|\(\?<\w+>|\\k<', self.source) or 'u' in self.flags or 'y' in self.flags or 'd' in self.flags:
            raise Unmodeled('js-regexp')
        try:
            self.re = re.compile(self.source, flags)
        except re.error:
            raise Unmodeled('js-regexp')
        self.glob = 'g' in self.flags


# ---- conversions -------------------------------------------------------------------------------------------------------------------------

def is_num(v):
    return isinstance(v, float)


def js_num_str(x):
    if x != x:
        return 'NaN'
    if x in (math.inf, -math.inf):
        return 'Infinity' if x > 0 else '-Infinity'
    if x == 0:
        return '0'
    if x == int(x) and abs(x) < 9007199254740992:
        return str(int(x))
    r = repr(abs(x))
    sign = '-' if x < 0 else ''
    # Python's repr is the shortest round-trip digits; rewrite as ECMAScript's Number::toString
    if 'e' in r:
        mant, exp = r.split('e')
        e10 = int(exp)
    else:
        mant, e10 = r, 0
    if '.' in mant:
        ip, fp = mant.split('.')
    else:
        ip, fp = mant, ''
    digits = (ip + fp).lstrip('0')
    lead = len(ip + fp) - len((ip + fp).lstrip('0'))
    point = len(ip) + e10 - lead   # decimal point position relative to the start of `digits`
    digits = digits.rstrip('0') or '0'
    k = len(digits)
    n = point
    if k <= n <= 21:
        return sign + digits + '0' * (n - k)
    if 0 < n <= 21:
        return sign + digits[:n] + '.' + digits[n:]
    if -6 < n <= 0:
        return sign + '0.' + '0' * (-n) + digits
    e = n - 1
    es = ('+' if e >= 0 else '-') + str(abs(e))
    if k == 1:
        return sign + digits + 'e' + es
    return sign + digits[0] + '.' + digits[1:] + 'e' + es


def to_str(v):
    if isinstance(v, str):
        return v
    if v is UNDEF:
        return 'undefined'
    if v is None:
        return 'null'
    if v is True:
        return 'true'
    if v is False:
        return 'false'
    if isinstance(v, float):
        return js_num_str(v)
    if isinstance(v, JArr):
        return ','.join('' if x is UNDEF or x is None else to_str(x) for x in v)
    if isinstance(v, JObj):
        return '[object Object]'
    if isinstance(v, (Func, Native)):
        raise Unmodeled('js-function-to-string')
    if isinstance(v, Rt):
        raise Unmodeled('computed-value-expression')
    raise Unmodeled('host-to-string')


def to_num(v):
    if isinstance(v, float):
        return v
    if v is True:
        return 1.0
    if v is False or v is None:
        return 0.0
    if v is UNDEF:
        return math.nan
    if isinstance(v, str):
        s = v.strip()
        if s == '':
            return 0.0
        if re.fullmatch(r'[+-]?(\d+\.?\d*([eE][+-]?\d+)?|\.\d+([eE][+-]?\d+)?)', s):
            return float(s)
        if re.fullmatch(r'0[xX][0-9a-fA-F]+', s):
            return float(int(s, 16))
        if s in ('Infinity', '+Infinity'):
            return math.inf
        if s == '-Infinity':
            return -math.inf
        return math.nan
    if isinstance(v, JArr):
        return to_num(to_str(v))
    if isinstance(v, JObj):
        return math.nan
    if isinstance(v, Rt):
        raise Unmodeled('computed-value-expression')
    raise Unmodeled('host-to-number')


def truthy(v):
    if isinstance(v, Rt) and v.made:
        return True   # an object a constructor or a factory made
    if isinstance(v, Rt):
        raise Unmodeled('computed-value-expression')
    if isinstance(v, (HostElem, HostObj)) and v.nullable:
        raise Unmodeled('host-node-may-be-null')
    if isinstance(v, HostEffect) and v.nullable:
        raise Unmodeled('host-effect-may-be-null')   # `animation.effect` may be null: a fact of the library
    if v is UNDEF or v is None or v is False:
        return False
    if isinstance(v, float):
        return not (v == 0 or v != v)
    if isinstance(v, str):
        return v != ''
    return True


def typeof(v):
    if v is UNDEF:
        return 'undefined'
    if v is None:
        return 'object'
    if isinstance(v, bool):
        return 'boolean'
    if isinstance(v, float):
        return 'number'
    if isinstance(v, str):
        return 'string'
    if isinstance(v, (Func, Native, BoundMethod, StepFunc)):
        return 'function'
    if isinstance(v, Rt):
        if v.kind in ('s', 'n', 'b'):
            return {'s': 'string', 'n': 'number', 'b': 'boolean'}[v.kind]
        raise Unmodeled('computed-value-expression')   # a string or null (`sn`), or a value of a type only the library knows
    return 'object'


def strict_eq(a, b):
    if isinstance(a, HostFmap) or isinstance(b, HostFmap):
        raise Unmodeled('binding-object-identity')   # [SameObject] of a map: the library's maps are views named by their rule, so which object a script holds is its binding's to keep
    if isinstance(a, Rt) or isinstance(b, Rt):
        raise Unmodeled('computed-value-expression')
    if isinstance(a, HostEffect) or isinstance(b, HostEffect):
        raise Unmodeled('animation-effect-identity')   # every read of `animation.effect` is a fresh handle here: the identity is the library's (assert_equals asks it)
    if isinstance(a, bool) or isinstance(b, bool):
        return isinstance(a, bool) and isinstance(b, bool) and a == b
    if isinstance(a, float) and isinstance(b, float):
        return a == b
    if isinstance(a, str) and isinstance(b, str):
        return a == b
    if a is UNDEF or b is UNDEF:
        return a is b
    if a is None or b is None:
        return a is b
    return a is b


def loose_eq(a, b):
    if isinstance(a, Rt) or isinstance(b, Rt):
        raise Unmodeled('computed-value-expression')
    if isinstance(a, HostEffect) or isinstance(b, HostEffect):
        raise Unmodeled('animation-effect-identity')
    if (a is None or a is UNDEF) and (b is None or b is UNDEF):
        return True
    if a is None or a is UNDEF or b is None or b is UNDEF:
        return False
    if type(a) is type(b) or (isinstance(a, (JArr, JObj)) and isinstance(b, (JArr, JObj))):
        return strict_eq(a, b)
    if isinstance(a, (JArr, JObj, Func, Native)) or isinstance(b, (JArr, JObj, Func, Native)):
        if isinstance(a, (JArr,)) and not isinstance(b, (JArr, JObj)):
            return loose_eq(to_str(a), b)
        if isinstance(b, (JArr,)) and not isinstance(a, (JArr, JObj)):
            return loose_eq(a, to_str(b))
        return False
    return to_num(a) == to_num(b)


def same_value(a, b):
    """testharness' assert_equals: `===`, except that NaN equals NaN and 0 differs from -0."""
    if isinstance(a, float) and isinstance(b, float):
        if a != a and b != b:
            return True
        if a == 0 and b == 0:
            return math.copysign(1, a) == math.copysign(1, b)
        return a == b
    return strict_eq(a, b)


# ---- the document, as the page's script sees it -----------------------------------------------------------------------------------------

def camel_to_css(name):
    if name == 'cssFloat':
        return 'float'
    if name.startswith('--') or '-' in name:
        return name
    out = re.sub(r'([A-Z])', lambda m: '-' + m.group(1).lower(), name)
    if re.match(r'(webkit|moz|ms|o)-', out):
        out = '-' + out
    return out


def fmt_value(v):
    """testharness' format_value, for the messages the evaluator itself writes (constants)."""
    if isinstance(v, str):
        return '"' + v.replace('\\', '\\\\').replace('"', '\\"') + '"'
    if v is UNDEF:
        return 'undefined'
    if v is None:
        return 'null'
    if isinstance(v, (bool, float)):
        return to_str(v)
    if isinstance(v, JArr):
        return '[' + ', '.join(fmt_value(x) for x in v) + ']'
    return 'object "%s"' % to_str(v) if isinstance(v, JObj) else 'object'


def is_string_like(v):
    """A string, or a register that is one for sure: `+` with it is a concatenation, whatever the other operand is (an `any` register is one only when the other is a string)."""
    return isinstance(v, str) or (isinstance(v, Rt) and v.kind in ('s', 'sn'))


def is_number_like(v):
    """A number, or a register that is one."""
    return isinstance(v, float) or (isinstance(v, Rt) and v.kind == 'n')


def operand(v):
    """The operand field of an op for a value: a constant or a register."""
    if isinstance(v, Rt):
        return 'r:' + v.reg
    if isinstance(v, HostElem):
        return 'e:' + v.name
    if isinstance(v, HostObj):
        return 'o:' + v.name
    if isinstance(v, HostAnim):
        return 'a:' + v.name   # an Animation object: two are the same when they are the same animation, which the runner knows
    if isinstance(v, HostEffect):
        return 'f:' + v.anim   # an effect: two are the same when they are the same effect, which the runner knows
    if isinstance(v, str):
        return 's:' + v
    if isinstance(v, bool):
        return 'b:' + ('true' if v else 'false')
    if isinstance(v, float):
        return 'n:' + ('-0' if v == 0 and math.copysign(1.0, v) < 0 else js_num_str(v))
    if v is None:
        return 'N:'
    if v is UNDEF:
        return 'u:'
    raise Unmodeled('host-operand')


class Host:
    """An object of the document: the evaluator knows its name in the program, never its state."""
    kind = 'host'

    def __init__(self, name):
        self.name = name


class HostElem(Host):
    """A node of the document (an element, a text node, a fragment): the evaluator knows its name in the program, not what it is. ``nullable``: the lookup that made it may have found nothing, so
    the page's use of it as a condition is a fact of the document that the evaluator cannot decide."""

    def __init__(self, name, nullable=False, root=False):
        Host.__init__(self, name)
        self.nullable = nullable
        self.root = root   # the node is a shadow root (what attachShadow() and .shadowRoot gave): the members of a DocumentFragment that an element has not
        self.props = {}    # the properties the page gave the object itself (``target.measure = function () {...}``): see EXPANDO
        self.tag = None    # the tag the script made it with, when it made it
        self.attrs = None  # the attributes the markup gave it (a dict: a name with no value is None), for an element of a list known offline; valid while the program has not changed an attribute


class HostCell(Host):
    """A variable of the page that the handlers of an event change as the events come (a counter, a list of what each event gave): the evaluator cannot know its value, the runner holds it (``cnew``,
    ``lcnt``, ``lcol``) and a read of it is a register (``cget``). ``kind``: ``n`` a number, ``a`` an array."""

    def __init__(self, name, kind):
        Host.__init__(self, name)
        self.kind = kind


class HostStyle(Host):
    """A CSSStyleDeclaration: ``computed`` is getComputedStyle()'s, else the element's style attribute."""

    def __init__(self, name, computed):
        Host.__init__(self, name)
        self.computed = computed


class HostClassList(Host):
    pass


class HostObj(Host):
    """A style sheet, a rule or a media list of the document: the evaluator knows its name in the program and its kind, never its state. ``nullable``: the lookup that made it may have found
    null or undefined, so a condition on it is the program's to decide at run time."""

    def __init__(self, name, kind, nullable=True):
        Host.__init__(self, name)
        self.kind = kind
        self.nullable = nullable


class HostParams(Host):
    """`getParameters()` of a CSSFunctionRule: the list of `FunctionParameter` dictionaries, read at run time (``rpcount``, ``rparam``). ``name`` is the rule's."""


class HostParam(Host):
    """One element of the list: ``name`` is the rule's, ``index`` the element's."""

    def __init__(self, name, index):
        Host.__init__(self, name)
        self.index = index


class HostStyleItems(Host):
    """`Array.from(style)`: the array the iteration of a block makes, read at run time (``sflen``, ``sfitem``: the replay in a browser calls Array.from, the runner reads the block's length and items)."""


class HostFmap(Host):
    """A `CSSFontFeatureValuesMap` of a rule (`rule.styleset`): a view, read and written at run time (the ``fm`` ops)."""

    def __init__(self, owner, which):
        Host.__init__(self, which)
        self.owner = owner
        self.which = which
        self.iterators = []   # what to tell each iterator the page holds of a deletion


class HostRuleList(Host):
    """`cssRules` of a sheet or of a grouping rule: indexed at run time."""

    def __init__(self, owner):
        Host.__init__(self, 'rules')
        self.owner = owner


class HostSheetList(Host):
    """`document.styleSheets` (kind 'doc') or `document.adoptedStyleSheets` (kind 'adopted'); with ``root`` (the name of a node), the same lists of that shadow root."""

    def __init__(self, kind, root=None):
        Host.__init__(self, kind)
        self.kind = kind
        self.root = root


class HostCtor(Host):
    """An interface object of the page (CSSStyleSheet, CSSStyleRule...): what `instanceof` and `new` take."""


class HostList(Host):
    """A NodeList or an HTMLCollection, indexed at run time (its length is not known offline): the elements a selector matches (``kind`` 'qsa'), or the children of a node ('elements': `children`,
    'nodes': `childNodes`)."""

    def __init__(self, root, selector, kind='qsa', known=None):
        Host.__init__(self, 'list')
        self.root = root
        self.selector = selector
        self.kind = kind
        self.known = known   # for a static list of the document made while the markup is as the page has it: the attributes (a dict each) of the elements the selector matches, in tree order; the length is then known offline


class HostDoc(Host):
    pass


class HostAnimList(Host):
    """The result of `getAnimations()`: a static array whose length only the library knows (``ga`` made it)."""


class HostAnim(Host):
    """An Animation object (a CSSAnimation or a CSSTransition: which, only the library knows): the name is its name in the program."""


class HostPromise(Host):
    """`animation.ready` and `animation.finished`: the promise the Animation has *now*. The model keeps a promise for each generation and settles it when the specification does (animation.h), so
    the value is the generation: ``gen`` is the register that holds it (``pgen``). Two reads are the same promise object when the animation, the member and the generation are the same."""

    def __init__(self, anim, which, gen):
        Host.__init__(self, 'promise')
        self.anim = anim
        self.which = which
        self.gen = gen


class HostEffect(Host):
    """An effect: `animation.effect` (``aeff``: the effect the animation has now, which may be null) or `new KeyframeEffect(...)` (``enew``). ``anim`` is its name in the program (an effect handle the runner
    keeps; the field keeps the name it had when only `animation.effect` made one). ``nullable``: it came from `animation.effect`, which the library may say is null."""

    def __init__(self, anim, nullable=False):
        Host.__init__(self, 'effect')
        self.anim = anim
        self.nullable = nullable


class HostKfList(Host):
    """The result of `effect.getKeyframes()`: a static array whose length only the library knows (``ekf`` made it)."""


class HostKfFrame(Host):
    """One keyframe of a ``HostKfList``: its members are read from the library when they are read."""

    def __init__(self, lst, index):
        Host.__init__(self, 'kfframe')
        self.lst = lst
        self.index = index


class HostTiming(Host):
    """The dictionary `effect.getTiming()` (``which`` 'timing') or `effect.getComputedTiming()` ('computed') returned: its members are read from the library when they are read."""

    def __init__(self, anim, which):
        Host.__init__(self, 'timing')
        self.anim = anim
        self.which = which


class HostWindow(Host):
    pass


class HostTest(Host):
    pass


class HostMath(Host):
    pass


class HostCSS(Host):
    """The CSS namespace object: `supports` and `escape` are calls of the library (registers), the rest is not modeled."""


# the ops that change the tree, an attribute, a style attribute or a rule: after one the runner's document is no longer a parse of a prefix of the markup
SHEET_OPS = {'sheetof', 'nsheets', 'sheetat', 'newsheet', 'replacesync', 'rlen', 'ruleat', 'rparent', 'rsheet', 'rstyle', 'omedia', 'kfind', 'ownernode', 'ownerrule', 'rattr', 'rtype',
             'shattr', 'insertrule', 'deleterule', 'rclear', 'flushdoc', 'addrule', 'removerule', 'appendrule', 'rset', 'sdisabled', 'rclass', 'fmsize', 'fmkey', 'fmget', 'fmat', 'fmhas', 'fmset', 'fmdelete', 'fmclear', 'mtext', 'mlen', 'mitem', 'mset', 'mappend', 'mdelete', 'rinst', 'rpcount', 'rparam', 'sinst', 'sfarr', 'klen', 'kat', 'adoptset',
             'adoptpush', 'adoptn', 'adoptat', 'rnsheets', 'rsheetat', 'radoptset', 'radoptpush', 'radoptn', 'radoptat', 'try', 'endtry'}
MUTATING_OPS = SHEET_OPS | {'sclear', 'setattr', 'rmattr', 'classadd', 'classremove', 'classtoggle', 'sset', 'ssetv', 'sattrset', 'sattrsetv', 'scsstext', 'scsstextv', 'sremove',
                'create', 'ctext', 'ccomment', 'cfrag', 'attach', 'clone', 'append', 'prepend', 'replacechildren', 'appendchild', 'insertbefore', 'removechild', 'replacechild', 'remove', 'before', 'after',
                'replacewith', 'tcset', 'tcsetv', 'dset', 'ihset', 'ihsetu'}

STYLE_METHODS = {'getPropertyValue', 'getPropertyPriority', 'setProperty', 'removeProperty', 'item'}
STYLE_NON_PROPS = {'length', 'cssText', 'parentRule', 'cssFloat'}
ARRAY_MUTATORS = ('push', 'pop', 'shift', 'unshift', 'splice', 'sort', 'reverse', 'fill', 'copyWithin')
MUTATORS = re.compile(r'^(setAttribute|removeAttribute|setProperty|removeProperty|append|appendChild|prepend|remove|removeChild|insertBefore|replaceWith|replaceChildren|replaceChild|'
                      r'insertAdjacent\w*|add|toggle|replace|replaceSync|insertRule|deleteRule|attachShadow|adoptedStyleSheets|cloneNode|setAttributeNS|removeAttributeNS|'
                      r'toggleAttribute|setHTMLUnsafe|importNode|adoptNode|createElement\w*|write|open|close|click|focus|blur|showPopover|hidePopover|showModal|requestFullscreen)$')


def may_mutate(node, funcs, seen, depth=0):
    """Whether the AST can change the world: an assignment to a member, a call of a mutating method, or anything the evaluator does not read. Conservative."""
    if depth > 6 or not isinstance(node, (tuple, list)):
        return False
    if isinstance(node, list):
        return any(may_mutate(x, funcs, seen, depth) for x in node)
    k = node[0] if node else None
    if k == 'unsup':
        return node[1] != 'js-class'   # a class declaration changes nothing until it is used
    if k == 'new':
        callee = node[1]
        return not (isinstance(callee, tuple) and callee[0] == 'id' and callee[1] in ('Array', 'Object', 'Error', 'TypeError', 'RangeError'))
    if k in ('asg', 'upd'):
        tgt = node[2] if k == 'asg' else node[3]
        if isinstance(tgt, tuple) and tgt[0] in ('mem', 'idx'):
            return True
    if k == 'call':
        callee = node[1]
        if isinstance(callee, tuple) and callee[0] == 'mem' and MUTATORS.match(callee[2]):
            return True
        if isinstance(callee, tuple) and callee[0] == 'id' and callee[1] in funcs and callee[1] not in seen:
            seen.add(callee[1])
            if may_mutate(funcs[callee[1]], funcs, seen, depth + 1):
                return True
    if k == 'un' and node[1] == 'delete':
        return True
    return any(may_mutate(x, funcs, seen, depth) for x in node[1:] if isinstance(x, (tuple, list)))


def declared_names(node, out):
    """Every name a function body declares anywhere inside it (parameters, var/let/const, function declarations, loop and catch bindings)."""
    if not isinstance(node, (tuple, list)):
        return
    if isinstance(node, list):
        for x in node:
            declared_names(x, out)
        return
    k = node[0] if node else None
    if k == 'var':
        for target, init in node[2]:
            out.update(pattern_names(target))
    elif k in ('forof', 'forin'):
        if node[1] is not None:
            out.update(pattern_names(node[2]))
    elif k == 'fdecl':
        out.add(node[1])
    elif k == 'try' and node[2] is not None:
        out.update(pattern_names(node[2]))
    elif k == 'func':
        for p in node[1]:
            out.update(pattern_names(p))
    for x in node[1:]:
        if isinstance(x, (tuple, list)):
            declared_names(x, out)


def outer_writes(node, declared, out):
    """The names the AST assigns to without declaring them: variables of the page, whose value the evaluator loses with a test it cannot run."""
    if not isinstance(node, (tuple, list)):
        return
    if isinstance(node, list):
        for x in node:
            outer_writes(x, declared, out)
        return
    k = node[0] if node else None
    if k in ('asg', 'upd'):
        t = node[2] if k == 'asg' else node[3]
        if isinstance(t, tuple):
            names = pattern_names(t) if t[0] in ('pid', 'parr', 'pobj') else []
            out.update(n for n in names if n not in declared)
    for x in node[1:]:
        if isinstance(x, (tuple, list)):
            outer_writes(x, declared, out)


def writes_outer(node, declared):
    out = set()
    outer_writes(node, declared, out)
    return bool(out)


def func_may_change_world(fn_node, funcs):
    """Whether a test function can change the document or a variable of the page."""
    declared = set()
    declared_names(fn_node, declared)
    return may_mutate(fn_node[2], funcs, set()) or writes_outer(fn_node[2], declared)


class Scope:
    __slots__ = ('vars', 'parent', 'fn')

    def __init__(self, parent=None, fn=False):
        self.vars = {}
        self.parent = parent
        self.fn = fn

    def lookup(self, name):
        s = self
        while s is not None:
            if name in s.vars:
                return s
            s = s.parent
        return None


class TestState:
    def __init__(self, index, name):
        self.index = index
        self.name = name
        self.cleanups = []
        self.failed = False
        self.opt_used = False      # an optional chain over a lookup that may have found nothing was evaluated: the page goes on with undefined where the runner fails the test
        self.opt_pending = False   # ... and no assertion that undefined cannot pass has consumed it yet


class TestRecord:
    def __init__(self, index, name):
        self.index = index
        self.name = name
        self.reason = None   # None: modeled; else the construct (without the code prefix)


class PageResult:
    def __init__(self):
        self.ops = []
        self.tests = []          # TestRecord, in the order the page made them
        self.static_calls = 0
        self.quirks = False
        self.html = ''
        self.ids = []


def js_to_fixed2(x):
    """`x.toFixed(2)` for a finite number: the integer n for which n / 100 is closest to x, the larger of two (so the exact value of x decides, and half rounds up); the sign is kept for a negative x."""
    from decimal import Decimal, ROUND_HALF_UP
    neg = x < 0
    n = int((Decimal(-x if neg else x) * 100).to_integral_value(rounding=ROUND_HALF_UP))
    return ('-' if neg else '') + '%d.%02d' % (n // 100, n % 100)


NUMBER_RE = re.compile(r'-?\d*\.\d+(e-?\d+)?')


def round_numbers(value):
    """`roundNumbers` of interpolation-testcommon.js: every decimal number to two places, the trailing zeros and a bare point dropped, and `-0` as `0`."""
    def one(m):
        n = float(m.group(0))
        t = js_to_fixed2(n)
        t = re.sub(r'\.\d+', lambda q: re.sub(r'0+$', '', q.group(0)), t, count=1)
        t = re.sub(r'\.$', '', t, count=1)
        t = re.sub(r'^-0$', '0', t, count=1)
        return t
    return NUMBER_RE.sub(one, value)


def normalize_value(value):
    """`normalizeValue` of interpolation-testcommon.js for a value with no url(): `roundNumbers`, a space after every token, the whitespace collapsed."""
    t = round_numbers(value)
    t = re.sub(r'([\w\d.]+|[^\s])', lambda m: m.group(1) + ' ', t)
    return re.sub(r'\s+', ' ', t)


class Interp:
    def __init__(self, ids, dom_ready_flags=None):
        self.ops = []
        self.steps = 0
        self.regs = 0
        self.nodes = 0
        self.tests = []
        self.cur = None            # TestState
        self.poisoned = False
        self.try_depth = 0
        self.ids = set(ids)
        self.doc_elements = []     # (tag, attrs) of the elements of the document's tree the script can see, from the markup (a page's lists of elements by selector are known offline while nothing has changed the tree)
        self.template_ids = set()  # the ids, among those, of elements that are templates: `.content` of one is its fragment
        self.empty_ids = set()     # the ids, among those, of elements with nothing in them (no element, no text): taking one out of the tree, or changing it, cannot move a template
        self.template_inner_ids = 0   # elements with an id inside a template (the page's: a clone of a template's content can give the document an element with an id)
        self.glob = Scope(None, True)
        self.funcs = {}            # name -> function body AST (for may_mutate)
        self.stale = False         # the document of this script is longer than the one the runner holds and the program has changed it: it cannot be parsed again
        self.extent = None         # the length of the markup the runner's document was parsed from (a prefix of the page), None before the first `doc`
        self.mutated = False
        self.title = None
        self.default_names = 0
        self.tainted = set()       # page variables a test the evaluator could not run assigns: their value is not known
        self.loop = Loop(self)     # the microtasks and the waits of a promise_test
        self.queued = []           # the promise_tests the script that is running has made
        self.guard_depth = 0       # `if` statements on a value of the library that are being written as ops (an await inside one would let other ops land in it)
        self.in_helper = False     # a modeled helper script is running (it may assign to the window)
        self.interpolation_page = False   # the page loaded interpolation-testcommon.js
        self.cell_listeners = {}   # id of a listener function that counts or collects -> the cell it feeds (removeEventListener)
        self.block_depth = 0       # the body of a listener is being written as the ops of a block (``hl``): the runner runs them at every dispatch
        self.block_ids = set()     # the names of those blocks (removed by ``hrm``, not ``lrm``)
        self.block_cells = set()   # the names of the arrays of the page that the blocks push onto: cells the runner keeps
        self.shadow_page = False   # the page has a shadow tree (the runner's style update does not reach one)
        self.reveals = {}          # test index (as text) -> [(mode, value)] of CSS_CSSOM_SCRIPT_REVEALS for this page
        self.revealed = {}         # test index -> how many of them have been used
        self.install_globals()

    # ---- values the control flow of a page depends on ----
    def reveal(self, v):
        """A value only the library has, on which the page's own control flow depends (a loop bound, a branch, a string the page takes apart with a function of its own). The evaluator never asks
        the library: the value is the line of CSS_CSSOM_SCRIPT_REVEALS for this test, and the op ``expect`` makes the runner (and the browsers, in the replay) fail the test when what it has is
        not that value, so that a program is only ever the page's own run on an engine that gives the answers it was made for. Without a line the construct is not modeled."""
        key = str(self.cur.index) if self.cur is not None else '-'
        entries = self.reveals.get(key, ())
        used = self.revealed.get(key, 0)
        if used >= len(entries) or self.try_depth or self.guard_depth or self.block_depth:
            raise Unmodeled('computed-value-expression')
        mode, value = entries[used]
        kind = {str: ('s', 'sn', 'any'), float: ('n', 'any', 'T'), bool: ('b', 'any')}[type(value)]
        if v.kind == 'T' and isinstance(value, float):
            pass
        elif v.kind not in kind:
            raise Unmodeled('computed-value-expression')
        self.revealed[key] = used + 1
        self.emit('expect', operand(v), mode, operand(value))
        return value

    def settle(self, v):
        """The value itself, or for a value of the library the one the control flow of the page needs."""
        return self.reveal(v) if isinstance(v, Rt) and not v.made else v

    def truth(self, v):
        return truthy(self.settle(v))

    # ---- ops ----
    def emit(self, *fields):
        if len(self.ops) > MAX_OPS:
            raise Unmodeled('op-limit')
        if fields[0] in MUTATING_OPS:
            self.mutated = True
        self.ops.append(tuple(str(f) for f in fields))

    def enter_script(self, end, visible_ids, visible_templates=(), visible_empty=(), visible_elements=()):
        """A script is about to run. The document it sees is the markup up to and including its own end tag (the parser has inserted the script element and no more): the runner
        parses that prefix (``doc``), which is possible while the program has not changed the tree, since a parse of a longer prefix would lose the change."""
        self.ids = set(visible_ids)
        self.template_ids = set(visible_templates)
        self.empty_ids = set(visible_empty)
        self.doc_elements = list(visible_elements)
        self.ops.append(('script', str(end)))
        if self.extent == end:
            self.stale = False
        elif self.mutated and self.extent is not None:
            self.stale = True
        else:
            self.stale = False
            self.extent = end
            self.ops.append(('doc', str(end)))

    def new_reg(self):
        self.regs += 1
        return 'r%d' % self.regs

    def new_node(self, prefix):
        self.nodes += 1
        return '%s%d' % (prefix, self.nodes)

    TEXT_CHANGING = frozenset(('append', 'prepend', 'replacechildren', 'ihset', 'ihsetu', 'before', 'after', 'replacewith', 'appendchild', 'insertbefore', 'removechild', 'replacechild', 'remove', 'dset', 'tcsetv'))

    def script_text(self, el):
        """The `textContent` of an element the script made, when only the script has written it (a `create` and then `tcset`s: the harness builds a style sheet by `textContent +=`), else None: it
        is a value only the document has."""
        if el.tag is None:
            return None
        text = None
        for o in self.ops:
            if len(o) < 2 or o[1] != el.name:
                continue
            if o[0] == 'create':
                text = ''
            elif o[0] == 'tcset':
                text = o[2]
            elif o[0] in self.TEXT_CHANGING:
                return None
        return text

    def track_sizes(self, st, name):
        """A computed `grid-template-columns` or `-rows` is a list of the track sizes the layout gives: the pages of the interpolation harness that read it (``grid-template-*-neutral-keyframe-*``) are
        tests of the layout, which the library is not given (the `needs-layout` class is held at its count: no page is added to it). Other pages that read one are left as they are."""
        if self.interpolation_page and st.computed and re.sub(r'[^a-z]', '', name.lower()) in ('gridtemplatecolumns', 'gridtemplaterows'):
            pass

    def ids_may_change(self):
        """Whether the program has done anything that could give an element an id the markup did not (an attribute, innerHTML, a clone): then `#name` is a question for the runner. A clone of a
        template's content gives it only the ids that content has."""
        content = {o[1] for o in self.ops if o[0] == 'elem' and len(o) > 4 and o[2] == 'nav' and o[4] == 'templateContent'}
        return any((o[0] == 'clone' and not (o[2] in content and not self.template_inner_ids)) or o[0] in ('ihsetu', 'ihset', 'cfrag') or (o[0] == 'setattr' and len(o) > 2 and o[2].lower() == 'id') for o in self.ops)

    def tree_may_change(self):
        """Whether the program has taken a node of the markup out of the tree, or replaced one, so that an element the markup has may no longer be there. A change of a node the script made itself (its
        text, taking it out of the tree again) is not such a change."""
        made = {o[1] for o in self.ops if o[0] in ('create', 'ctext', 'ccomment', 'cfrag', 'clone')}
        for o in self.ops:
            if o[0] in ('dset', 'tcset', 'tcsetv', 'ihset', 'ihsetu', 'remove', 'replacechildren', 'replacewith'):
                if o[1] not in made:
                    return True
            elif o[0] == 'removechild':
                if o[2] not in made:
                    return True
            elif o[0] == 'replacechild':
                if o[3] not in made:
                    return True
        return False

    def template_may_have_moved(self):
        """tree_may_change() for the question of whether a `<template>` of the markup is still where it was: a change of an element that has nothing in it (and is not a template) is not one, since such an
        element is neither the template nor an element that contains it. The element is the one its register was found as by its id (``elem R byid ID``)."""
        made = {o[1] for o in self.ops if o[0] in ('create', 'ctext', 'ccomment', 'cfrag', 'clone')}
        byid = {o[1]: o[3] for o in self.ops if o[0] == 'elem' and len(o) > 3 and o[2] == 'byid'}

        def harmless(node):
            return node in made or (node in byid and byid[node] in self.empty_ids and byid[node] not in self.template_ids)
        for o in self.ops:
            if o[0] in ('dset', 'tcset', 'tcsetv', 'ihset', 'ihsetu', 'remove', 'replacechildren', 'replacewith'):
                if not harmless(o[1]):
                    return True
            elif o[0] == 'removechild':
                if not harmless(o[2]):
                    return True
            elif o[0] == 'replacechild':
                if not harmless(o[3]):
                    return True
        return False

    def need_dom(self):
        if self.stale:
            raise Unmodeled('script-before-markup-end')

    # ---- scope and globals ----
    def install_globals(self):
        g = self.glob.vars
        doc = HostDoc('document')
        win = HostWindow('window')
        g['document'] = doc
        g['window'] = win
        g['self'] = win
        g['globalThis'] = win
        g['undefined'] = UNDEF
        g['NaN'] = math.nan
        g['Infinity'] = math.inf
        g['Math'] = HostMath('Math')
        g['CSS'] = HostCSS('CSS')
        g['Element'] = JObj(prototype=JObj(animate=Native(lambda i, t, a: UNDEF, 'animate'), getAnimations=Native(lambda i, t, a: UNDEF, 'getAnimations')))   # `'animate' in Element.prototype`: both engines and the model have it
        g['console'] = JObj(log=Native(lambda i, t, a: UNDEF, 'log'), warn=Native(lambda i, t, a: UNDEF), error=Native(lambda i, t, a: UNDEF), info=Native(lambda i, t, a: UNDEF))
        g['matchMedia'] = Native(self.n_matchMedia, 'matchMedia')
        g['Promise'] = Native(lambda i, t, a: (_ for _ in ()).throw(JSThrow("Promise constructor cannot be invoked without 'new'", 'TypeError')), 'Promise')
        g['requestAnimationFrame'] = Native(self.n_requestAnimationFrame, 'requestAnimationFrame')
        g['setTimeout'] = Native(self.n_setTimeout, 'setTimeout')
        for name in ('test', 'promise_test', 'setup', 'assert_equals', 'assert_not_equals', 'assert_true', 'assert_false', 'assert_array_equals', 'assert_approx_equals', 'assert_greater_than',
                     'assert_less_than', 'assert_greater_than_equal', 'assert_less_than_equal', 'assert_in_array', 'assert_unreached', 'assert_regexp_match', 'assert_class_string',
                     'add_completion_callback', 'done', 'getComputedStyle', 'parseInt', 'parseFloat', 'isNaN', 'String', 'Number', 'Boolean', 'Array', 'Object', 'JSON', 'isFinite',
                     'assert_object_equals', 'assert_throws_dom', 'assert_throws_js', 'assert_throws_exactly', 'assert_implements', 'assert_implements_optional', 'promise_rejects_dom', 'assert_own_property'):
            fn = getattr(self, 'n_' + name, None) or self.n_unsupported(name)
            if name.startswith('assert_') or name.startswith('promise_rejects'):
                g[name] = Native(self.opt_checked(name, fn), name)
            else:
                g[name] = Native(fn, name)

    def opt_checked(self, name, fn):
        def checked(interp, this, a):
            self.opt_check(name, a)
            return fn(interp, this, a)
        return checked

    def n_matchMedia(self, interp, this, args):
        """`window.matchMedia(text)`: a MediaQueryList of the runner's document (its `media` and `matches` are reads of the library, `mql` and `mqread`)."""
        self.need_dom()
        if not args:
            raise Unmodeled('host-matchMedia-argument')   # a TypeError of the page
        if isinstance(args[0], Rt):
            raise Unmodeled('computed-value-expression')
        if isinstance(args[0], Host):
            raise Unmodeled('host-matchMedia-argument')
        n = self.new_node('o')
        self.emit('mql', n, to_str(args[0]))
        return HostObj(n, 'mql', False)

    def n_query_is_css_parseable(self, interp, this, args):
        """matchmedia-utils.js `query_is_css_parseable(query)`: the helper makes a `<style>`, inserts `@media <query>{}` into its sheet and reads the rule back; it leaves nothing in the
        page (the rules are deleted and the element removed in a `finally`). The runner does it on a constructed sheet, with the same insertRule (`mqcss`): a loop on a read and a
        `try`/`finally` are what the evaluator does not fold."""
        self.need_dom()
        if not args:
            raise Unmodeled('host-query_is_css_parseable-argument')
        if isinstance(args[0], Rt):
            raise Unmodeled('computed-value-expression')
        if isinstance(args[0], Host):
            raise Unmodeled('host-query_is_css_parseable-argument')
        r = self.new_reg()
        self.emit('mqcss', r, to_str(args[0]))
        return Rt(r, 'b')

    def override_helpers(self, scope):
        """After a modeled helper's declarations are hoisted and again after it has run (a helper that fills the window does so when it runs): the functions the evaluator cannot fold (a loop on
        a read, a sort of values only the library has, a comparison of two times) are the runner's."""
        if 'query_is_css_parseable' in scope.vars and isinstance(scope.vars['query_is_css_parseable'], Func):
            scope.vars['query_is_css_parseable'] = Native(self.n_query_is_css_parseable, 'query_is_css_parseable')
        for name, native in (('waitForAnimationFrames', self.n_waitForAnimationFrames), ('waitForNextFrame', self.n_waitForNextFrame), ('assert_end_event_batch_equal', self.n_assert_end_event_batch_equal),
                             ('assert_frames_equal', self.n_assert_frames_equal), ('assert_frame_lists_equal', self.n_assert_frame_lists_equal), ('armTimeoutWhenReady', self.n_armTimeoutWhenReady),
                             ('assert_own_property', self.n_assert_own_property), ('find_target', self.n_find_target),
                             ('assert_style_value_equals', self.n_assert_style_value_equals), ('assert_style_value_array_equals', self.n_assert_style_value_array_equals),
                             ('assert_style_value_array_unordered_equals', self.n_assert_style_value_array_unordered_equals), ('assert_numeric_type_equals', self.n_assert_numeric_type_equals),
                             ('assert_color_channel_approx_equals', self.n_assert_color_channel_approx_equals), ('assert_matrix_approx_equals', self.n_assert_matrix_approx_equals)):
            if isinstance(scope.vars.get(name), Func):
                scope.vars[name] = Native(native, name)

    def n_find_target(self, interp, this, a):
        """css-mixins/resources/utils.js `find_target([element])`: the first element with `id=target` in the element, its light tree and, below each element, its open shadow tree (depth first, the children before the
        shadow root). A recursion on what the document has (``e.id``, ``e.children``, ``e.shadowRoot``) is what the evaluator does not fold: the runner walks the tree (`elem N ftarget E`), and the replay writes
        the helper's own function."""
        self.need_dom()
        if len(a) != 1 or not isinstance(a[0], JArr) or len(a[0]) != 1 or not isinstance(a[0][0], HostElem) or a[0][0].root:
            raise Unmodeled('helper-find_target-arguments')
        n = self.new_node('e')
        self.emit('elem', n, 'ftarget', a[0][0].name)
        return HostElem(n, True)

    def n_assert_end_event_batch_equal(self, interp, this, a):
        """helper.js `assert_end_event_batch_equal(evts, propertyNames, elapsedTimes, pseudoElement = '')`: the events and the expectations are sorted by property name and compared one by one. The sort of the
        events is a sort of values only the library has, so the runner does it (``ebatch``); the checks of the helper's own arguments are its first two assertions, made here."""
        self.need_test()
        if len(a) < 3 or not isinstance(a[0], JArr) or not isinstance(a[1], JArr) or not all(isinstance(e, HostEvent) for e in a[0]) or not all(isinstance(p, str) for p in a[1]):
            raise Unmodeled('helper-assert_end_event_batch_equal-arguments')
        evts, names, times = a[0], a[1], a[2]
        pseudo = a[3] if len(a) > 3 and a[3] is not UNDEF else ''
        if not isinstance(pseudo, str):
            raise Unmodeled('helper-assert_end_event_batch_equal-arguments')
        self.n_assert_equals(self, UNDEF, [float(len(evts)), float(len(names)), 'Test harness error: should have waited for the correct number of events'])
        if isinstance(times, float):
            times = JArr([times] * len(names))
        elif not (isinstance(times, JArr) and len(times) == len(names)):
            self.n_assert_true(self, UNDEF, [False, 'Test harness error: elapsedTimes must either be a number or an array of numbers with the same length as propertyNames'])
        elif not all(isinstance(x, float) for x in times):
            raise Unmodeled('helper-assert_end_event_batch_equal-arguments')
        regs = [ev.fields[n].reg for ev in evts for n, _ in EVENT_FIELDS]
        self.emit('ebatch', 's:' + pseudo, len(evts), *names, *[fmt_ms(t) for t in times], *regs)
        for ev in evts:
            ev.poisoned = True
        return UNDEF

    def n_unsupported(self, name):
        def f(interp, this, args):
            raise Unmodeled('harness-' + name)
        return f

    # ---- the harness ----
    def n_setup(self, interp, this, args):
        for a in args:
            if isinstance(a, (Func,)):
                self.call(a, UNDEF, [])
        return UNDEF

    def n_add_completion_callback(self, interp, this, args):
        return UNDEF

    def n_done(self, interp, this, args):
        return UNDEF

    def n_test(self, interp, this, args):
        rec = self.test_record(args)
        self.run_test(rec, args[0], False)
        return UNDEF

    def n_promise_test(self, interp, this, args):
        """`promise_test(body, name)`: the test is made now (the harness names it in order) and run after the script that made it, one at a time, each when the one before it is done."""
        if self.cur is not None:
            raise Unmodeled('harness-nested-test')
        rec = self.test_record(args)
        self.queued.append((rec, args[0]))
        return UNDEF

    def run_queued(self):
        """The promise_tests a script made, after it: each runs until its promise settles."""
        while self.queued:
            rec, fn = self.queued.pop(0)
            self.run_test(rec, fn, True)

    def test_record(self, args):
        if not args or not isinstance(args[0], Func):
            raise Unmodeled('harness-test-argument')
        if self.cur is not None:
            raise Unmodeled('harness-nested-test')
        idx = len(self.tests)
        name = ''
        if len(args) > 1 and args[1] is not UNDEF and not (isinstance(args[1], str) and args[1] == ''):
            try:
                name = to_str(args[1]) if not isinstance(args[1], Rt) else ''
            except Unmodeled:
                name = ''
        else:
            # testharness.js: the title of the page, then the title and a counter
            name = (self.title or '') + (' %d' % self.default_names if self.default_names > 0 else '')
            self.default_names += 1
        rec = TestRecord(idx, name)
        self.tests.append(rec)
        return rec

    def run_test(self, rec, body, is_promise):
        idx, name = rec.index, rec.name
        was_poisoned = self.poisoned
        checkpoint = len(self.ops)
        reg_checkpoint = self.regs
        self.cur = TestState(idx, name)
        self.loop.reset()
        self.emit('test', idx, name)
        if is_promise:
            self.emit('ptest')
        try:
            try:
                result = self.call(body, HostTest('t'), [HostTest('t')])
                if not is_promise and self.loop.outstanding():
                    raise Unmodeled('wait-pending-at-end')   # a callback or job the test started would run after it
                if is_promise and (self.shadow_page or any(o[0] == 'attach' for o in self.ops)):
                    raise Unmodeled('shadow-tree-in-a-promise-test')   # the runner's style update does not reach a shadow tree
                if is_promise:
                    if not isinstance(result, JPromise):
                        raise Unmodeled('harness-promise-test-body')
                    self.loop.drive(result)
                    if result.state == 'rejected':
                        if isinstance(result.value, AssertFail):
                            raise result.value
                        raise Unmodeled('js-exception')
                    if self.loop.outstanding():
                        raise Unmodeled('wait-pending-at-end')   # a callback of the page that has not run would run after the test
            except AssertFail as a:
                self.emit('fail', a.value)
            except JSThrow as t:
                raise Unmodeled('js-exception')
            # the cleanups run after the body, in reverse order, whether it passed or not
            self.emit('cleanup')
            for fn in reversed(self.cur.cleanups):
                try:
                    self.call(fn, HostTest('t'), [])
                except AssertFail:
                    pass
            if self.cur.opt_pending:
                raise Unmodeled('host-optional-chain-unchecked')   # nothing after the chain fails on undefined: the page would pass where the runner fails
            self.emit('end')
            if was_poisoned:
                # an earlier test the evaluator could not read may have changed the document: this one is read to name its own reason if it has one, and is not scored
                del self.ops[checkpoint:]
                self.regs = reg_checkpoint
                rec.reason = 'shared-state'
        except Unmodeled as u:
            del self.ops[checkpoint:]
            self.regs = reg_checkpoint
            rec.reason = u.construct
            if func_may_change_world(body.node, self.funcs):
                self.poisoned = True
            declared = set()
            declared_names(body.node, declared)
            outer_writes(body.node[2], declared, self.tainted)
        finally:
            self.cur = None
            self.loop.reset()

    # ---- events, frames and timers ----
    def n_Array(self, interp, this, args):
        """`Array(n)` and `Array(a, b)`, as `new Array(...)`."""
        if len(args) == 1 and isinstance(args[0], float) and not (args[0] == int(args[0]) and 0 <= args[0] < 4294967296):
            raise Unmodeled('js-Array-length')   # a RangeError of the page
        n = int(to_num(args[0])) if len(args) == 1 and isinstance(args[0], float) else None
        return JArr([UNDEF] * n) if n is not None else JArr(args)

    def n_requestAnimationFrame(self, interp, this, args):
        if not args or not isinstance(args[0], (Func, StepFunc, Native)):
            raise Unmodeled('host-requestAnimationFrame-argument')
        if self.block_depth:
            # the callback of a listener's body: a block of the listener's that the runner runs when the frame's events have all been dispatched (the explicit clock: the frame is the runner's)
            if not isinstance(args[0], (Func, StepFunc)):
                raise Unmodeled('host-requestAnimationFrame-argument')
            self.emit('hraf')
            self.loop.ids += 1
            self.call(args[0], UNDEF, [])
            self.emit('hend')
            return float(self.loop.ids)
        self.loop.ids += 1
        self.loop.add_wait(HostWait('raf', callback=args[0]))
        return float(self.loop.ids)

    def n_setTimeout(self, interp, this, args):
        if not args or not isinstance(args[0], (Func, StepFunc, Native)):
            raise Unmodeled('host-setTimeout-argument')
        if len(args) > 1 and not isinstance(args[1], float):
            raise Unmodeled('host-setTimeout-delay')   # a string or a value of the library is a delay the evaluator does not read
        ms = args[1] if len(args) > 1 else 0.0
        if len(args) > 2 or not (ms == ms) or ms < 0:
            raise Unmodeled('host-setTimeout-arguments')
        self.loop.ids += 1
        self.loop.add_wait(HostWait('timer', callback=args[0], ms=ms))
        return float(self.loop.ids)

    def n_waitForNextFrame(self, interp, this, args):
        """testcommon.js `waitForNextFrame()`: a promise that resolves at the next frame whose time is not the time it was called at (the helper asks for one more when the timeline's time has not moved).
        Every frame the runner runs moves the time, so it is one frame."""
        if args:
            raise Unmodeled('host-waitForNextFrame-argument')
        return self.loop.wait_promise('frames', count=1, on_frame=None)

    def n_assert_class_string(self, interp, this, a):
        """`assert_class_string(object, class_string, description)`: `Object.prototype.toString.call(object)` is `[object <class_string>]`. Of an Animation the class is the library's (a CSSAnimation or a
        CSSTransition), which only it knows."""
        self.need_test()
        if len(a) >= 2 and isinstance(a[0], Rt) and a[0].kind == 'T' and isinstance(a[1], str):
            # a Typed OM object: its class string is its interface's name (``yclass``)
            r = self.new_reg()
            self.emit('yclass', r, operand(a[0]), 'tag')   # the tag of Object.prototype.toString, which undefined and null have and constructor.name does not
            r2 = self.new_reg()
            self.emit('scat', r2, 's:[object ', 'r:' + r, 's:]')   # `Object.prototype.toString.call(object)`, which the harness compares with "[object <class_string>]"
            self.runtime_assert('assert_equals', [Rt(r2, 's'), '[object %s]' % a[1]], self.desc(a, 2))
            return UNDEF
        if len(a) < 2 or not isinstance(a[0], HostAnim) or not isinstance(a[1], str):
            raise Unmodeled('harness-assert_class_string-argument')
        msg = self.desc(a, 2)
        r = self.new_reg()
        self.emit('aget', r, a[0].name, 'className')
        self.runtime_assert('assert_equals', [Rt(r, 's'), a[1]], msg)
        return UNDEF

    def n_waitForAnimationFrames(self, interp, this, args):
        """helper.js `waitForAnimationFrames(count, onFrame)`: a promise that resolves after that many frames, each of which runs onFrame. (The helper compares the timeline's time with its time at the
        start, which is a comparison of a fact of the library with another; every frame the runner runs moves the time, so it is `count` frames.)"""
        n = args[0] if args and isinstance(args[0], float) else None
        on_frame = args[1] if len(args) > 1 and isinstance(args[1], (Func, StepFunc)) else None
        if n is None or n != int(n) or n < 1 or (len(args) > 1 and args[1] is not UNDEF and on_frame is None):
            raise Unmodeled('host-waitForAnimationFrames-argument')
        return self.loop.wait_promise('frames', count=int(n), on_frame=on_frame)

    def new_event_watcher(self, args):
        """`new EventWatcher(t, node, types, timeoutPromise)`: listeners on the element for the types (the runner dispatches the events of a frame to them, and a failed assertion of the harness's
        handler is a failed test)."""
        if len(args) < 3 or not isinstance(args[0], HostTest) or not isinstance(args[1], HostElem):
            raise Unmodeled('host-EventWatcher-arguments')
        types = [args[2]] if isinstance(args[2], str) else list(args[2]) if isinstance(args[2], JArr) else None
        if not types or not all(isinstance(x, str) for x in types):
            raise Unmodeled('host-EventWatcher-types')
        self.need_event_types(types)
        timeout = args[3] if len(args) > 3 and args[3] is not UNDEF else None
        if timeout is not None and not isinstance(timeout, (Func, Native)):
            raise Unmodeled('host-EventWatcher-timeout')
        name = self.new_node('w')
        self.emit('lw', name, args[1].name, *types)
        return HostWatcher(name, args[1].name, types, timeout)

    def need_event_types(self, types):
        """The events the library reports are those of CSS Transitions and of CSS Animations (the playback events of an Animation, `finish` and `cancel`, are dispatched at the Animation and are not watched)."""
        for t in types:
            if t not in TRANSITION_EVENTS and t not in ANIMATION_EVENTS:
                raise Unmodeled('animation-event-' + t)

    def timeout_frames(self, fn):
        """The frames of an EventWatcher's timeout function: ``fastEventsTimeout`` (waitForAnimationFrames(n)), or a promise of Animations' `ready` that then does (``Promise.all([a.ready, b.ready]).then(() =>
        fastEventsTimeout())``, the helper's ``armTimeoutWhenReady``: the harness gives up n frames after they are ready). The function runs where the waits it makes are not the page's (they are captured
        and dropped, writing no op), the promises of Animations in it are taken as settled, and what it then waits for must be one count of frames."""
        n_ops = len(self.ops)
        saved = self.loop.capture
        self.loop.capture = []
        try:
            tp = self.call(fn, UNDEF, [])
            got = self.loop.capture
            # the readiness of the animations is a fact of the library the timeout does not wait on here: it settles at once, and what follows is the count of frames
            for _ in range(8):
                held = [x for x in got if x.kind == 'hostpromise' and x.pending]
                if not held:
                    break
                for x in held:
                    x.pending = False
                    self.loop.resolve(x.promise, UNDEF)
                self.loop.drain()
            frames = [x for x in got if x.kind == 'frames' and x.pending]
        finally:
            self.loop.capture = saved
        if any(o[0] not in ('pgen', 'aat') for o in self.ops[n_ops:]):
            raise Unmodeled('host-EventWatcher-timeout')
        del self.ops[n_ops:]   # the reads of the Animations the function made and of the generations of their promises: the replay gives the watcher the count of frames
        if not isinstance(tp, JPromise) or len(frames) != 1 or frames[0].on_frame is not None or any(x.pending and x.kind != 'frames' for x in got):
            raise Unmodeled('host-EventWatcher-timeout')
        return frames[0].count

    def watcher_get(self, w, key, for_call):
        if key == 'wait_for':
            def wait_for(i, a):
                if w.waiting:
                    p = JPromise()
                    self.loop.reject(p, JSThrow('Already waiting for an event or events'))
                    return p
                types = [a[0]] if a and isinstance(a[0], str) else list(a[0]) if a and isinstance(a[0], JArr) else None
                if not types or not all(isinstance(x, str) for x in types):
                    raise Unmodeled('host-wait_for-types')
                self.need_event_types(types)
                record_all = False
                if len(a) > 1 and a[1] is not UNDEF:
                    if not isinstance(a[1], JObj) or any(k != 'record' for k in a[1]):
                        raise Unmodeled('host-wait_for-options')
                    record_all = a[1].get('record') == 'all'
                budget = 0
                if w.timeout is not None:
                    # the timeout is the promise of waitForAnimationFrames(n): n frames; the harness gives up when they are over
                    budget = self.timeout_frames(w.timeout)
                if w.budget is not None and w.budget != budget:
                    raise Unmodeled('host-EventWatcher-timeout')
                w.budget = budget
                w.waiting = True
                return self.loop.wait_promise('event', watcher=w, types=types, record_all=record_all, budget=budget, armed=False, op_pos=len(self.ops))
            return BoundMethod(wait_for)
        if key == 'stop_watching':
            def stop(i, a):
                self.emit('lstop', w.name)
                return UNDEF
            return BoundMethod(stop)
        raise Unmodeled('harness-EventWatcher-' + key)

    def add_event_listener(self, el, a):
        if len(a) < 2 or not isinstance(a[0], str):
            raise Unmodeled('host-addEventListener-arguments')
        etype, handler = a[0], a[1]
        self.need_event_types([etype])
        opts = a[2] if len(a) > 2 else UNDEF
        once = False
        if isinstance(opts, JObj) and set(opts) <= {'once'}:
            once = truthy(opts.get('once'))
        elif opts is not UNDEF and opts is not False:
            raise Unmodeled('host-addEventListener-options')
        if isinstance(handler, ResolveFn) and not handler.reject and once:
            handler.promise.wait = self.loop.add_wait(HostWait('eventonce', element=el.name, type=etype, promise=handler.promise))
            return UNDEF
        message = forbidden_message(handler)
        if message is not None and not once:
            self.emit('lf', el.name, etype, message)
            return UNDEF
        if not once and self.cell_listener(el, etype, handler):
            return UNDEF
        if not once and self.block_listener(el, etype, handler):
            return UNDEF
        done = self.once_handler(handler) if once else None
        if done is not None:
            # a once listener that removes other listeners and resolves the promise of the page: the wait of the page ends at the event, and the removals are made as the event comes
            promise, removals = done
            wait = self.loop.add_wait(HostWait('eventonce', element=el.name, type=etype, promise=promise, after=removals))
            promise.wait = wait
            return UNDEF
        # a listener whose body does more than resolve the promise of the page (style changes, reads that bring the style up to date, requestAnimationFrame): the body runs as the event comes, which is
        # the op that waits for the event (`ewaito`) followed by the ops the body makes, and the promise is the one its `resolve()` settles. A listener that is not `once` is still there for the events
        # after that one, whose body the program does not have: the page must not let time pass again in the test (Loop.turn), and until then it sees the one event
        promise = self.resolving_listener(handler)
        if promise is not None:
            promise.wait = self.loop.add_wait(HostWait('eventonce', element=el.name, type=etype, promise=promise, handler=handler, persistent=not once))
            return UNDEF
        raise Unmodeled('host-addEventListener-handler')

    @staticmethod
    def pushed_names(node, out):
        """The names `x` of the calls `x.push(...)` in a piece of a program (a statement, an expression, a list of them)."""
        if isinstance(node, tuple):
            if node and node[0] == 'call' and isinstance(node[1], tuple) and node[1][0] == 'mem' and node[1][2] == 'push' and not node[1][3] and isinstance(node[1][1], tuple) and node[1][1][0] == 'id':
                out.add(node[1][1][1])
            for x in node:
                Interp.pushed_names(x, out)
        elif isinstance(node, list):
            for x in node:
                Interp.pushed_names(x, out)

    def block_listener(self, el, etype, handler):
        """A listener of the page with a body the runner can run at every dispatch: its statements are written as the ops of a block (``hl``, ..., ``hend``) with the fields of the event in registers, a
        requestAnimationFrame inside it a block of its own (``hraf``) that the runner runs when the frame's events have all been dispatched, a branch on the event a guard, a push onto an array of the page
        (made a cell first, outside the block) ``hpush``, and the rejection of the page's promise ``hfail``. A body the evaluator cannot write so raises Unmodeled and the test with it."""
        parts = self.handler_parts(handler)
        if self.cur is None or parts is None or not parts[2] or self.block_depth:
            return False
        fn, param, body = parts
        if fn.node[4] or len(fn.node[1]) > 1:
            return False
        # a body that changes a variable of the page, an array it made, or an object (`n++`, `a.push(1)` of a list that has something in it, `o.x = 1`) would change it once, here, and not at every dispatch: the
        # evaluator could not know the page's state after the events, which only the runner sees. The statements it may have are those a guard may (no assignment to anything outside it, nothing that leaves the body).
        declared = set()
        declared_names(body, declared)
        if param is not None:
            declared.add(param)
        check = [st[1] if st[0] == 'ret' and st[1] is not None else st for st in body] if len(body) == 1 else body
        names_pushed = set()
        self.pushed_names(body, names_pushed)
        cells_to_be = {n for n in names_pushed if (fn.scope.lookup(n) is not None and isinstance(fn.scope.lookup(n).vars[n], JArr) and len(fn.scope.lookup(n).vars[n]) == 0)}
        saved = self.block_cells
        self.block_cells = self.block_cells | cells_to_be
        self.block_depth += 1
        try:
            safe = self.guard_safe(check, declared) and not self.assigns_member(body)
        finally:
            self.block_depth -= 1
            self.block_cells = saved
        if not safe:
            return False
        # the arrays of the page the body pushes onto are cells the runner keeps, made before the block (a cell made inside it would be made again at every dispatch)
        names = set()
        self.pushed_names(body, names)
        for name in sorted(names):
            scope = fn.scope.lookup(name)
            if scope is None:
                continue
            cur = scope.vars[name]
            if isinstance(cur, JArr) and len(cur) == 0:
                cell = HostCell(self.new_node('c'), 'a')
                self.emit('cnew', cell.name, 'a', '')
                scope.vars[name] = cell
                self.block_cells.add(name)
        self.need_event_types([etype])
        ident = self.new_node('h')
        regs = [self.new_reg() for _ in EVENT_FIELDS]
        event = HostEvent(self.new_node('v'), {n: Rt(r, k) for (n, k), r in zip(EVENT_FIELDS, regs)}, etype)
        self.emit('hl', ident, el.name, etype, *regs)
        self.block_depth += 1
        try:
            self.call(handler, UNDEF, [event])
        except (AssertFail, JSThrow):
            raise Unmodeled('uncaught-in-callback')
        finally:
            self.block_depth -= 1
        self.emit('hend')
        self.cell_listeners[id(fn)] = ident
        self.block_ids.add(ident)
        return True

    @classmethod
    def assigns_member(cls, node):
        """Whether a piece of a program assigns to (or updates) a member of an object: `o.x = 1`, `a[0]++`."""
        if isinstance(node, tuple):
            if node and node[0] in ('asg', 'upd'):
                t = node[2] if node[0] == 'asg' else node[3]
                if isinstance(t, tuple) and t[0] == 'mem':
                    return True
            return any(cls.assigns_member(x) for x in node)
        if isinstance(node, list):
            return any(cls.assigns_member(x) for x in node)
        return False

    def resolving_listener(self, handler):
        """The promise a listener resolves at the top level of its body (``resolve()`` of the executor that registered it), when the listener is a plain function of at most one parameter, else None."""
        parts = self.handler_parts(handler)
        if parts is None or not parts[2]:
            return None
        fn, param, body = parts
        node = fn.node
        if node[4] or len(node[1]) > 1:
            return None   # an async function, or a pattern of parameters
        promise = None
        for st in body:
            if st[0] == 'expr' and st[1][0] == 'call' and st[1][1][0] == 'id':
                target = self.get_var(fn.scope, st[1][1][1])
                if isinstance(target, ResolveFn) and not target.reject:
                    if promise is not None and promise is not target.promise:
                        return None
                    promise = target.promise
        return promise

    def handler_parts(self, handler):
        """The parameter name and the statements of a function of the page (an arrow function or a function expression): what a listener's body is read from."""
        if isinstance(handler, StepFunc):
            handler = handler.fn
        if not isinstance(handler, Func):
            return None
        node = handler.node
        param = None
        if node[1]:
            if len(node[1]) != 1 or node[1][0][0] != 'pid':
                return None
            param = node[1][0][1]
        return handler, param, node[2]

    def cell_listener(self, el, etype, handler):
        """A listener whose whole body is the one thing the runner can do as the events come: add to a counter of the page (``n++``, ``n--``, ``n += 2``) or push a field of the event to an array of the
        page (``a.push(e.elapsedTime)``). The variable becomes a cell (``cnew``), the listener an op (``lcnt``, ``lcol``), and the reads of the variable registers (``cget``, ``clen``, ``carr``)."""
        parts = self.handler_parts(handler)
        if self.cur is None or parts is None or len(parts[2]) != 1 or parts[2][0][0] not in ('expr', 'ret'):
            return False   # (a listener the page makes outside a test would outlive the cells the runner drops at the next test)
        fn, param, st = parts[0], parts[1], parts[2][0][1]
        kind = delta = field = var = None
        if st[0] == 'upd' and st[3][0] == 'pid':
            kind, var, delta = 'n', st[3][1], 1.0 if st[1] == '++' else -1.0
        elif st[0] == 'asg' and st[1] in ('+=', '-=') and st[2][0] == 'pid' and st[3][0] == 'num':
            kind, var, delta = 'n', st[2][1], st[3][1] if st[1] == '+=' else -st[3][1]
        elif (st[0] == 'call' and st[1][0] == 'mem' and st[1][2] == 'push' and not st[1][3] and st[1][1][0] == 'id' and len(st[2]) == 1 and st[2][0][0] == 'mem'
              and st[2][0][1] == ('id', param) and param is not None and st[2][0][2] in ('elapsedTime', 'animationName', 'propertyName', 'type', 'pseudoElement') and not st[2][0][3]):
            kind, var, field = 'a', st[1][1][1], st[2][0][2]
            if (field == 'animationName' and etype not in ANIMATION_EVENTS) or (field == 'propertyName' and etype not in TRANSITION_EVENTS):
                raise Unmodeled('host-cell-field')   # undefined on this kind of event
            if field == 'animationName':
                field = 'propertyName'
        else:
            return False
        scope = fn.scope.lookup(var) if var != param else None   # a name the listener's own parameter shadows is not the page's variable
        if scope is None:
            return False
        cur = scope.vars[var]
        if isinstance(cur, HostCell):
            if cur.kind != kind:
                raise Unmodeled('host-cell-kind')
            cell = cur
        else:
            if kind == 'n' and not isinstance(cur, float):
                return False
            if kind == 'a' and not (isinstance(cur, JArr) and len(cur) == 0):
                return False
            cell = HostCell(self.new_node('c'), kind)
            self.emit('cnew', cell.name, kind, fmt_ms(cur) if kind == 'n' else '')
            scope.vars[var] = cell
        self.need_event_types([etype])
        if kind == 'n':
            self.emit('lcnt', el.name, etype, cell.name, fmt_ms(delta))
        else:
            self.emit('lcol', el.name, etype, cell.name, field)
        self.cell_listeners[id(fn)] = cell.name
        return True

    def once_handler(self, handler):
        """A listener whose body removes listeners of the page that counted or collected (``el.removeEventListener(type, listener)``) and resolves the promise of the page: ``(promise, ops)``, else None."""
        parts = self.handler_parts(handler)
        if parts is None or not parts[2]:
            return None
        fn, param, body = parts
        promise = None
        removals = []
        for st in body:
            if st[0] != 'expr' or st[1][0] != 'call':
                return None
            call = st[1]
            if call[1][0] == 'id' and not call[2]:
                target = self.get_var(fn.scope, call[1][1])
                if not (isinstance(target, ResolveFn) and not target.reject) or promise is not None:
                    return None
                promise = target.promise
            elif call[1][0] == 'mem' and call[1][2] == 'removeEventListener' and len(call[2]) == 2 and call[2][1][0] == 'id':
                el = self.eval(call[1][1], fn.scope)
                listener = self.get_var(fn.scope, call[2][1][1])
                cell = self.cell_listeners.get(id(listener))
                if not isinstance(el, HostElem) or cell is None or call[2][0][0] != 'str':
                    return None
                removals.append(('hrm' if cell in self.block_ids else 'lrm', cell))
            else:
                return None
        return (promise, removals) if promise is not None else None

    def get_var(self, scope, name):
        s = scope.lookup(name)
        return s.vars[name] if s is not None else None

    def note_optional_chain(self):
        """`x?.y` over a rule, a sheet or a media list that the lookup may not have found: the runner models it as `x.y`, so where the page's chain would stop (undefined) the runner fails the test with
        the TypeError of a read of null. That agrees with the page only where the page's assertion fails on undefined too, so the test is read only if every assertion after the chain is one that
        undefined cannot pass (``opt_check``), and the chain is consumed by one."""
        self.need_test()
        self.cur.opt_used = True
        self.cur.opt_pending = True

    def opt_check(self, name, a):
        """The assertions a test may make after an optional chain: `assert_equals` against a string, a number or a boolean, and `assert_true` of a register (`x instanceof C`, a comparison):
        undefined passes neither. Any other (a comparison with undefined or with a value the runner knows, `assert_false`, `assert_not_equals`, an array) could pass on undefined."""
        if self.cur is None or not self.cur.opt_used:
            return
        if name == 'assert_equals' and len(a) >= 2 and isinstance(a[1], (str, float, bool)):
            self.cur.opt_pending = False
            return
        if name == 'assert_true' and a and isinstance(a[0], Rt):
            self.cur.opt_pending = False
            return
        if name == 'assert_array_equals' and a and isinstance(a[0], HostStyleItems):
            self.cur.opt_pending = False   # Array.from(undefined) is a TypeError of the page, and the runner's read of a block that is not there fails the test as one
            return
        raise Unmodeled('host-optional-chain-assert')

    def need_test(self):
        if self.cur is None:
            raise Unmodeled('harness-assert-outside-test')

    def desc(self, a, k):
        if len(a) > k:
            try:
                return to_str(a[k]) if not isinstance(a[k], Rt) else ''
            except Unmodeled:
                return ''
        return ''

    def runtime_assert(self, op, vals, msg):
        if self.try_depth:
            raise Unmodeled('harness-assert-in-try')
        self.emit(op, *([operand(v) for v in vals] + [msg]))

    def fail(self, text, msg):
        raise AssertFail(('assert_%s: %s%s' % (text, (msg + ' ') if msg else '', '')).strip())

    def n_assert_equals(self, interp, this, a):
        self.need_test()
        msg = self.desc(a, 2)
        if len(a) < 2:
            raise Unmodeled('harness-assert-arity')
        if isinstance(a[0], HostPromise) or isinstance(a[1], HostPromise):
            return self.promise_identity('assert_equals', a, msg)
        if isinstance(a[0], HostAnim) or isinstance(a[1], HostAnim):
            return self.animation_identity('assert_equals', a, msg)
        if isinstance(a[0], HostEffect) or isinstance(a[1], HostEffect):
            return self.effect_identity('assert_equals', a, msg)
        if isinstance(a[0], Rt) or isinstance(a[1], Rt) or (isinstance(a[0], (HostElem, HostObj)) and a[0] is not a[1]) or (isinstance(a[1], (HostElem, HostObj)) and a[0] is not a[1]):
            if any(not isinstance(x, (Rt, str, float, bool, HostElem, HostObj)) and x is not None and x is not UNDEF for x in a[:2]):
                raise Unmodeled('computed-value-compared-with-object')
            self.runtime_assert('assert_equals', a[:2], msg)
            return UNDEF
        if not same_value(a[0], a[1]):
            raise AssertFail('assert_equals: %sexpected %s but got %s' % (msg + ' ' if msg else '', fmt_value(a[1]), fmt_value(a[0])))
        return UNDEF

    def n_assert_not_equals(self, interp, this, a):
        self.need_test()
        msg = self.desc(a, 2)
        if len(a) < 2:
            raise Unmodeled('harness-assert-arity')
        if isinstance(a[0], HostPromise) or isinstance(a[1], HostPromise):
            return self.promise_identity('assert_not_equals', a, msg)
        if isinstance(a[0], HostAnim) or isinstance(a[1], HostAnim):
            return self.animation_identity('assert_not_equals', a, msg)
        if isinstance(a[0], HostEffect) or isinstance(a[1], HostEffect):
            return self.effect_identity('assert_not_equals', a, msg)
        if isinstance(a[0], Rt) or isinstance(a[1], Rt) or (isinstance(a[0], (HostElem, HostObj)) and a[0] is not a[1]) or (isinstance(a[1], (HostElem, HostObj)) and a[0] is not a[1]):
            if any(not isinstance(x, (Rt, str, float, bool, HostElem, HostObj)) and x is not None and x is not UNDEF for x in a[:2]):
                raise Unmodeled('computed-value-compared-with-object')
            self.runtime_assert('assert_not_equals', a[:2], msg)
            return UNDEF
        if strict_eq(a[0], a[1]) or (isinstance(a[0], float) and isinstance(a[1], float) and a[0] != a[0] and a[1] != a[1]):
            raise AssertFail('assert_not_equals: %sgot disallowed value %s' % (msg + ' ' if msg else '', fmt_value(a[0])))
        return UNDEF

    def n_assert_true(self, interp, this, a):
        self.need_test()
        msg = self.desc(a, 1)
        if not a:
            raise Unmodeled('harness-assert-arity')
        if isinstance(a[0], Rt):
            self.runtime_assert('assert_true', a[:1], msg)
            return UNDEF
        if a[0] is not True:
            raise AssertFail('assert_true: %sexpected true got %s' % (msg + ' ' if msg else '', fmt_value(a[0])))
        return UNDEF

    def n_assert_false(self, interp, this, a):
        self.need_test()
        msg = self.desc(a, 1)
        if not a:
            raise Unmodeled('harness-assert-arity')
        if isinstance(a[0], Rt):
            self.runtime_assert('assert_false', a[:1], msg)
            return UNDEF
        if a[0] is not False:
            raise AssertFail('assert_false: %sexpected false got %s' % (msg + ' ' if msg else '', fmt_value(a[0])))
        return UNDEF

    def n_assert_unreached(self, interp, this, a):
        self.need_test()
        raise AssertFail('assert_unreached: %sReached unreachable code' % (self.desc(a, 0) + ' ' if self.desc(a, 0) else ''))

    def n_assert_in_array(self, interp, this, a):
        self.need_test()
        msg = self.desc(a, 2)
        if len(a) < 2 or not isinstance(a[1], JArr):
            raise Unmodeled('harness-assert-arity')
        if isinstance(a[0], Rt):
            if any(not isinstance(x, (Rt, str, float, bool)) and x is not None and x is not UNDEF for x in a[1]):
                raise Unmodeled('computed-value-compared-with-object')
            if self.try_depth:
                raise Unmodeled('harness-assert-in-try')
            self.emit('assert_in_array', operand(a[0]), *([operand(x) for x in a[1]] + [msg]))
            return UNDEF
        if not any(strict_eq(a[0], x) for x in a[1]):
            raise AssertFail('assert_in_array: %svalue %s not in array %s' % (msg + ' ' if msg else '', fmt_value(a[0]), fmt_value(a[1])))
        return UNDEF

    def n_assert_array_equals(self, interp, this, a):
        self.need_test()
        msg = self.desc(a, 2)
        if len(a) < 2:
            raise Unmodeled('harness-assert-arity')
        if isinstance(a[0], HostAnimList) and isinstance(a[1], JArr) and len(a[1]) == 0:
            r = interp.new_reg()
            interp.emit('alen', r, a[0].name)
            self.runtime_assert('assert_equals', [Rt(r, 'n'), 0.0], msg)   # an array of no animations has the length 0
            return UNDEF
        if isinstance(a[0], HostStyleItems) and isinstance(a[1], JArr) and all(isinstance(x, str) for x in a[1]):
            # the array the iteration of the block makes against the names the page expects: the runner compares the block's items, the replay asks the browser's iteration (``sfarr``)
            if self.try_depth:
                raise Unmodeled('harness-assert-in-try')
            self.emit('sfarr', a[0].name, len(a[1]), *([operand(x) for x in a[1]] + [msg]))
            return UNDEF
        if isinstance(a[0], HostCell) and a[0].kind == 'a' and isinstance(a[1], HostCell) and a[1].kind == 'a':
            # two lists that handlers collected: the runner compares them (``carr2``)
            if self.try_depth:
                raise Unmodeled('harness-assert-in-try')
            self.emit('carr2', a[0].name, a[1].name, msg)
            return UNDEF
        if isinstance(a[0], HostCell) and a[0].kind == 'a' and isinstance(a[1], JArr) and all(isinstance(x, (float, str)) for x in a[1]):
            # the list a handler collected, against the values the page expects: the runner compares them (``carr``)
            if self.try_depth:
                raise Unmodeled('harness-assert-in-try')
            self.emit('carr', a[0].name, len(a[1]), *[operand(x) for x in a[1]], msg)
            return UNDEF
        if isinstance(a[0], Rt) and a[0].kind == 'T' and a[0].known == {'numbers': True} and isinstance(a[1], JArr) and all(isinstance(x, float) for x in a[1]):
            # the integers of a feature value map against the integers the page expects: the runner compares them (``numarr``)
            if self.try_depth:
                raise Unmodeled('harness-assert-in-try')
            self.emit('numarr', operand(a[0]), len(a[1]), *[operand(x) for x in a[1]], msg)
            return UNDEF
        if isinstance(a[0], Rt) and a[0].kind == 'T' and isinstance(a[1], JArr):
            # the items an iteration of a Typed OM object gives against an array of them: the runner compares them (``yassert_sv_arr``)
            if self.try_depth:
                raise Unmodeled('harness-assert-in-try')
            self.emit('yassert_sv_arr', typed_arg(self, a[0]), typed_arg(self, a[1]), *([typed_arg(self, msg)] if msg else []))
            return UNDEF
        for x in a[:2]:
            if not isinstance(x, JArr):
                raise Unmodeled('harness-assert-array-argument')
        if any(isinstance(y, Rt) for x in a[:2] for y in x):
            if len(a[0]) != len(a[1]):
                raise AssertFail('assert_array_equals: %slengths differ, expected array %s length %d, got %s length %d' % (msg + ' ' if msg else '', fmt_value(a[1]), len(a[1]), fmt_value(a[0]), len(a[0])))
            for x, y in zip(a[0], a[1]):
                self.n_assert_equals(interp, this, [x, y, msg])
            return UNDEF
        if len(a[0]) != len(a[1]) or not all(same_value(x, y) for x, y in zip(a[0], a[1])):
            raise AssertFail('assert_array_equals: %sexpected array %s got %s' % (msg + ' ' if msg else '', fmt_value(a[1]), fmt_value(a[0])))
        return UNDEF

    def n_assert_object_equals(self, interp, this, a):
        """`assert_object_equals(getParameters(), [{name, type, defaultValue}...])`: the list of the dictionaries compared member by member (its length, then each member the page lists; the member
        it does not list, `defaultValue`, is undefined). Any other pair is not modeled."""
        self.need_test()
        msg = self.desc(a, 2)
        if len(a) < 2 or not isinstance(a[0], HostParams) or not isinstance(a[1], JArr):
            raise Unmodeled('harness-assert-object-argument')
        for e in a[1]:
            if not isinstance(e, JObj) or any(k not in ('name', 'type', 'defaultValue') or not isinstance(v, str) for k, v in e.items()):
                raise Unmodeled('harness-assert-object-argument')
        r = interp.new_reg()
        interp.emit('rpcount', r, a[0].name)
        self.runtime_assert('assert_equals', [Rt(r, 'n'), float(len(a[1]))], msg)
        for k, e in enumerate(a[1]):
            for field in ('name', 'type', 'defaultValue'):
                rr = interp.new_reg()
                interp.emit('rparam', rr, a[0].name, str(k), field)
                self.runtime_assert('assert_equals', [Rt(rr, 'any'), e[field] if field in e else UNDEF], msg)
        return UNDEF

    def numeric_assert(self, name, a, test, nargs):
        self.need_test()
        msg = self.desc(a, nargs)
        if len(a) < nargs:
            raise Unmodeled('harness-assert-arity')
        if any(isinstance(x, Rt) for x in a[:nargs]):
            self.runtime_assert(name, a[:nargs], msg)
            return UNDEF
        if not all(isinstance(x, float) for x in a[:nargs]):
            raise AssertFail('%s: %swrong type' % (name, msg + ' ' if msg else ''))
        if not test(*a[:nargs]):
            raise AssertFail('%s: %sfailed for %s' % (name, msg + ' ' if msg else '', ', '.join(fmt_value(x) for x in a[:nargs])))
        return UNDEF

    def throws(self, kind, name, fn):
        """The function of assert_throws_dom() or assert_throws_js(): its ops run between `throws` and `endthrows`, and the runner takes the first failure among them as the exception."""
        self.need_test()
        self.emit('throws', kind, name)
        self.call(fn, UNDEF, [])
        self.emit('endthrows')

    def n_assert_throws_dom(self, interp, this, a):
        # assert_throws_dom(type, func, description) (or, for a frame's constructor, type, constructor, func, description: not modeled)
        if len(a) < 2 or len(a) > 3 or not isinstance(a[0], str) or not isinstance(a[1], Func) or (len(a) == 3 and not isinstance(a[2], str)):
            raise Unmodeled('harness-assert_throws_dom-argument')
        self.throws('dom', LEGACY_DOM_ERRORS.get(a[0], a[0]), a[1])   # testharness.js takes the legacy code names ('NO_MODIFICATION_ALLOWED_ERR') for the names of the DOMExceptions with those codes
        return UNDEF

    def n_promise_rejects_dom(self, interp, this, a):
        """`promise_rejects_dom(t, type, promise, description)`: the promise of an Animation is rejected with a DOMException of that name; the wait is the runner's (``pwait``), which fails the test when
        the promise is fulfilled or rejected with another name."""
        self.need_test()
        if len(a) < 3 or not isinstance(a[1], str) or not isinstance(a[2], HostPromise):
            raise Unmodeled('harness-promise_rejects_dom-argument')
        return self.loop.wait_promise('hostpromise', host=a[2], expect='dom:' + a[1])

    def animation_identity(self, name, a, msg):
        """`assert_equals` and `assert_not_equals` of two Animation objects: the same object when they are the same animation (the binding has one object for each; two reads of getAnimations()
        give two handles here, which the runner compares by the animation)."""
        if not (isinstance(a[0], HostAnim) and isinstance(a[1], HostAnim)):
            raise Unmodeled('animation-object-identity')   # an Animation compared with a value of another kind
        self.runtime_assert(name, a[:2], msg)
        return UNDEF

    def effect_identity(self, name, a, msg):
        """`assert_equals` and `assert_not_equals` of an effect with an effect or null: the same object when the library says they are the same effect (``f:`` operands, resolved when the op runs)."""
        if not all(isinstance(x, HostEffect) or x is None for x in a[:2]):
            raise Unmodeled('animation-effect-identity')
        self.runtime_assert(name, a[:2], msg)
        return UNDEF

    def n_assert_frames_equal(self, interp, this, a):
        """css-animations/support/testcommon.js `assert_frames_equal(actual, expected, name)`: the keys of the two sorted and equal, then each value (`offset` when a number and `computedOffset` within a
        tolerance). The keys of a keyframe the library made are only known to it, so the runner compares (``kfcmp``) with the expected members as data."""
        self.need_test()
        if len(a) < 2 or not isinstance(a[0], HostKfFrame) or not isinstance(a[1], JObj):
            raise Unmodeled('helper-assert_frames_equal-arguments')
        name = to_str(a[2]) if len(a) > 2 and isinstance(a[2], str) else ''
        want = {}
        for k, v in a[1].items():
            if not isinstance(v, (str, float)) and v is not None:
                raise Unmodeled('helper-assert_frames_equal-arguments')
            want[k] = v
        self.emit('kfcmp', a[0].lst, a[0].index, json.dumps(want), name)
        return UNDEF

    def n_armTimeoutWhenReady(self, interp, this, args):
        """testcommon.js `armTimeoutWhenReady(animation, timeoutPromise)`: the timeout function of an EventWatcher. The helper's function waits for `animation.ready` when the animation is pending and then starts
        the timeout, so that the time a user agent takes to make the animation ready is not counted against the events; its own branch on `animation.pending` is a fact of the library. The model's `ready` is
        the next frame, so the timeout here is the budget of the frames of `timeoutPromise` from the wait (one more frame than the helper gives an animation that is not pending, which only a timeout, never an
        event, can tell apart); a test that passes has the events in the first frames in both."""
        if len(args) < 2 or not isinstance(args[0], HostAnim) or not isinstance(args[1], (Func, Native)):
            raise Unmodeled('helper-armTimeoutWhenReady-arguments')
        return Native(lambda i, t, a: self.call(args[1], UNDEF, []), 'armTimeoutWhenReady')

    # ---- interpolation-testcommon.js ----
    def n_sanitizeUrls(self, interp, this, a):
        """`sanitizeUrls(value)` of the helper: a value with no `url("...")` in it is the value; the rest resolves each address against the page, which is not modeled."""
        v = a[0] if a else UNDEF
        if isinstance(v, str) and 'url(' not in v:
            return v
        if isinstance(v, Rt) and v.lit is not None and 'url(' not in v.lit:
            return v   # a string the runner made out of numbers and the page's own text: there is no url() in it
        raise Unmodeled('helper-sanitizeUrls-url')

    def n_roundNumbers(self, interp, this, a):
        v = a[0] if a else UNDEF
        if isinstance(v, str):
            return round_numbers(v)
        raise Unmodeled('helper-roundNumbers-argument')

    def n_normalizeValue(self, interp, this, a):
        """`normalizeValue(value)` of the helper: the numbers rounded to two places and a space after every token. A string the page wrote is folded here; a value the library gave is a register the
        runner normalizes (``normv``), by the same rules."""
        v = a[0] if a else UNDEF
        if isinstance(v, str):
            if 'url(' in v:
                raise Unmodeled('helper-sanitizeUrls-url')
            return normalize_value(v)
        if isinstance(v, Rt) and v.kind in ('s', 'sn', 'any'):
            r = self.new_reg()
            self.emit('normv', r, operand(v))
            return Rt(r, 's')
        raise Unmodeled('helper-normalizeValue-argument')

    def n_assert_own_property(self, interp, this, a):
        """testharness.js `assert_own_property(object, property_name, description)` of a keyframe `getKeyframes()` returned: the keyframe has the property (``kfhas``)."""
        self.need_test()
        if len(a) < 2 or not isinstance(a[0], HostKfFrame) or not isinstance(a[1], str):
            raise Unmodeled('harness-assert_own_property-argument')
        r = self.new_reg()
        self.emit('kfhas', r, a[0].lst, a[0].index, a[1])
        self.runtime_assert('assert_true', [Rt(r, 'b')], 'expected property %s missing%s' % (a[1], (' ' + self.desc(a, 2)) if len(a) > 2 else ''))
        return UNDEF

    def n_assert_frame_lists_equal(self, interp, this, a):
        """testcommon.js `assert_frame_lists_equal(actual, expected)`: the lengths, then each keyframe."""
        self.need_test()
        if len(a) < 2 or not isinstance(a[0], HostKfList) or not isinstance(a[1], JArr):
            raise Unmodeled('helper-assert_frame_lists_equal-arguments')
        r = self.new_reg()
        self.emit('kflen', r, a[0].name)
        self.runtime_assert('assert_equals', [Rt(r, 'n'), float(len(a[1]))], 'Number of keyframes should match')
        for i, ex in enumerate(a[1]):
            self.n_assert_frames_equal(interp, this, [HostKfFrame(a[0].name, str(i)), ex, 'Keyframe #%d' % i])
        return UNDEF

    def promise_identity(self, name, a, msg):
        """`assert_equals` and `assert_not_equals` of two promises of an Animation: the same promise object when the generation is the same (the model replaces the promise where the specification does)."""
        x, y = a[0], a[1]
        if not (isinstance(x, HostPromise) and isinstance(y, HostPromise)) or (x.anim, x.which) != (y.anim, y.which):
            raise Unmodeled('animation-promise-identity')   # another handle may be the same animation: two reads of getAnimations() give two handles here
        self.runtime_assert(name, [x.gen, y.gen], msg)
        return UNDEF

    def n_assert_throws_js(self, interp, this, a):
        if len(a) < 2 or len(a) > 3 or not isinstance(a[0], HostCtor) or a[0].name not in JS_ERRORS or not isinstance(a[1], Func) or (len(a) == 3 and not isinstance(a[2], str)):
            raise Unmodeled('harness-assert_throws_js-argument')
        self.throws('js', a[0].name, a[1])
        return UNDEF

    def n_assert_approx_equals(self, interp, this, a):
        return self.numeric_assert('assert_approx_equals', a, lambda x, y, e: abs(x - y) <= e, 3)

    def n_assert_greater_than(self, interp, this, a):
        return self.numeric_assert('assert_greater_than', a, lambda x, y: x > y, 2)

    def n_assert_less_than(self, interp, this, a):
        return self.numeric_assert('assert_less_than', a, lambda x, y: x < y, 2)

    def n_assert_greater_than_equal(self, interp, this, a):
        return self.numeric_assert('assert_greater_than_equal', a, lambda x, y: x >= y, 2)

    def n_assert_less_than_equal(self, interp, this, a):
        return self.numeric_assert('assert_less_than_equal', a, lambda x, y: x <= y, 2)

    def n_getComputedStyle(self, interp, this, a):
        self.need_dom()
        if not a or not isinstance(a[0], HostElem):
            raise Unmodeled('host-getComputedStyle-argument')
        pseudo = ''
        if len(a) > 1 and a[1] is not UNDEF:
            if isinstance(a[1], str):
                pseudo = a[1]
            elif a[1] is None:
                pseudo = ''
            else:
                raise Unmodeled('host-getComputedStyle-argument')
        s = self.new_node('s')
        self.emit('gcs', s, a[0].name, pseudo)
        return HostStyle(s, True)

    def regex_test(self, rx, args):
        """`/text/.test(s)`. Of a string only the library knows, a pattern with nothing but literal characters is `includes`, after both sides are lower-cased for the flag `i`."""
        v = args[0] if args else UNDEF
        if not isinstance(v, Rt):
            return bool(rx.re.search(to_str(v)))
        if rx.flags not in ('', 'i') or not re.fullmatch(r'[^\\^$.|?*+()\[\]{}]+', rx.source):
            raise Unmodeled('computed-value-expression')
        if v.kind == 'T':
            v = self.get(v, 'toString', for_call=True).call(self, [])
        if not (isinstance(v, Rt) and v.kind in ('s', 'any')):
            raise Unmodeled('computed-value-expression')
        needle = rx.source
        if rx.flags == 'i':
            v = self.get(v, 'toLowerCase', for_call=True).call(self, [])
            needle = needle.lower()
        return self.get(v, 'includes', for_call=True).call(self, [needle])

    def n_parseInt(self, interp, this, a):
        if a and isinstance(a[0], Rt):
            if a[0].kind not in ('s', 'sn', 'any') or (len(a) > 1 and a[1] not in (UNDEF, 10.0)):
                raise Unmodeled('computed-value-expression')
            r = self.new_reg()
            self.emit('pint', r, operand(a[0]))
            return Rt(r, 'n')
        s = to_str(a[0]).strip() if a else 'undefined'
        radix = int(to_num(a[1])) if len(a) > 1 and a[1] is not UNDEF else 10
        m = re.match(r'[+-]?\d+', s) if radix == 10 else None
        return float(int(m.group(0))) if m else math.nan

    def n_parseFloat(self, interp, this, a):
        if a and isinstance(a[0], Rt):
            if a[0].kind not in ('s', 'sn', 'any'):
                raise Unmodeled('computed-value-expression')
            r = self.new_reg()
            self.emit('pfloat', r, operand(a[0]))   # the leading number of a string the library gave (`getComputedStyle(div).marginLeft`): the runner reads it
            return Rt(r, 'n')
        s = to_str(a[0]).strip() if a else 'undefined'
        m = re.match(r'[+-]?(\d+\.?\d*([eE][+-]?\d+)?|\.\d+([eE][+-]?\d+)?)', s)
        return float(m.group(0)) if m else math.nan

    def n_isNaN(self, interp, this, a):
        if a and isinstance(a[0], Rt):
            if a[0].kind != 'n':
                raise Unmodeled('computed-value-expression')
            r = self.new_reg()
            self.emit('isnan', r, operand(a[0]))
            return Rt(r, 'b')
        x = to_num(a[0]) if a else math.nan
        return x != x

    def n_isFinite(self, interp, this, a):
        x = to_num(a[0]) if a else math.nan
        return x == x and x not in (math.inf, -math.inf)

    def n_String(self, interp, this, a):
        return to_str(a[0]) if a else ''

    def n_Number(self, interp, this, a):
        return to_num(a[0]) if a else 0.0

    def n_Boolean(self, interp, this, a):
        return truthy(a[0]) if a else False

    # ---- steps ----
    def tick(self):
        self.steps += 1
        if self.steps > STEP_LIMIT:
            raise Unmodeled('step-limit')

    # ---- calling ----
    def call(self, fn, this, args, sync=False):
        if isinstance(fn, Native):
            return fn.fn(self, this, args)
        if isinstance(fn, StepFunc):
            if fn.unreached is not None:
                raise AssertFail(fn.unreached)
            return self.call(fn.fn, this, args)
        if not isinstance(fn, Func):
            if isinstance(fn, Rt):
                raise Unmodeled('computed-value-expression')
            raise Unmodeled('js-call-non-function')
        node = fn.node
        if node[4] and not sync:
            return self.loop.start_async(fn, this, args)
        scope = Scope(fn.scope, True)
        if not node[3]:
            scope.vars['this'] = this
            scope.vars['arguments'] = JArr(args)
        for i, p in enumerate(node[1]):
            if p[0] == 'prest':
                self.bind(p[1], JArr(args[i:]), scope, 'let')
            else:
                self.bind(p, args[i] if i < len(args) else UNDEF, scope, 'let')
        if self.depth > 80:
            raise Unmodeled('js-recursion')
        self.depth += 1
        try:
            self.hoist(node[2], scope)
            body = node[2]
            for i, st in enumerate(body):
                if self.choice_of_returns(body, i, scope) or self.guarded_rest(body, i, scope):
                    break
                self.exec(st, scope)
        except ReturnSignal as r:
            return r.value
        finally:
            self.depth -= 1
        return UNDEF

    depth = 0
    allow_loops = False   # guard_safe(): loops, which the evaluator unrolls, are as harmless as their bodies (guarded_rest)

    def choice_of_returns(self, body, i, scope):
        """`if (c) return A; return B;`, the end of a function, where the library has `c`: the function returns what the runner picks (``select``), which asks the same as the page does since
        neither value may do more than ask. Raises ReturnSignal when the two statements are that choice; False when they are not."""
        st = body[i]
        if st[0] != 'if' or st[3] is not None or len(body) != i + 2 or body[i + 1][0] != 'ret':
            return False
        then = st[2]
        if then[0] == 'block' and len(then[1]) == 1:
            then = then[1][0]
        if then[0] != 'ret' or then[1] is None or body[i + 1][1] is None:
            return False
        test, negate = st[1], False
        if isinstance(test, tuple) and test[0] == 'un' and test[1] == '!':
            test, negate = test[2], True
        v = self.eval(test, scope)
        if not (isinstance(v, Rt) and v.kind in ('b', 's', 'any')):
            if truthy(v) != negate:
                raise ReturnSignal(self.eval(then[1], scope))
            raise ReturnSignal(self.eval(body[i + 1][1], scope))
        first, second = self.pure_operand(then[1], scope), self.pure_operand(body[i + 1][1], scope)
        raise ReturnSignal(self.select(v, second, first) if negate else self.select(v, first, second))

    def guarded_rest(self, body, i, scope):
        """`if (c) return;` of a function that returns nothing, where the library has `c` (`if (!CSS.supports(...)) return;`): the statements after it are ops under the guard, so that an engine
        which answers either way runs the program the page runs on it. True when the rest of the function has been written that way."""
        st = body[i]
        if st[0] != 'if' or st[3] is not None or i + 1 >= len(body) or self.guard_depth or self.block_depth or self.try_depth:
            return False
        then = st[2]
        if then[0] == 'block' and len(then[1]) == 1:
            then = then[1][0]
        if then != ('ret', None):
            return False
        rest = body[i + 1:]
        test, negate = st[1], False
        if isinstance(test, tuple) and test[0] == 'un' and test[1] == '!':
            test, negate = test[2], True
        if not (test[0] == 'call' and test[1][0] == 'mem' and test[1][1] == ('id', 'CSS') and test[1][2] == 'supports'):
            return False
        declared = set()
        declared_names(('block', rest), declared)
        self.allow_loops = True
        try:
            if not self.guard_safe(rest, declared):
                return False
        finally:
            self.allow_loops = False
        v = self.eval(test, scope)
        if not isinstance(v, Rt):
            return False
        self.emit('iftrue' if negate else 'iffalse', operand(v))
        self.guard_depth += 1
        try:
            for j, s in enumerate(rest):
                self.exec(s, scope)
        except AssertFail:
            raise Unmodeled('computed-value-expression')   # an assertion the evaluator can decide, which holds only on the side of the guard the page is on
        finally:
            self.guard_depth -= 1
        self.emit('endif')
        return True

    def hoist(self, body, scope):
        for st in body:
            if st[0] == 'fdecl':
                f = Func(st[2], scope, st[1])
                if self.in_helper and st[1] in ('normalizeValue', 'roundNumbers', 'sanitizeUrls'):
                    f = Native(getattr(self, 'n_' + st[1]), st[1])   # the string functions of interpolation-testcommon.js, which a value only the library has cannot go through (``normv``)
                scope.vars[st[1]] = f
                if st[1]:
                    self.funcs[st[1]] = st[2][2]

    # ---- binding ----
    def bind(self, pat, value, scope, kind):
        k = pat[0]
        if k == 'pid':
            if kind == 'var':
                s = scope
                while not s.fn:
                    s = s.parent
                s.vars[pat[1]] = value
            elif kind == 'assign':
                s = scope.lookup(pat[1]) or self.glob
                s.vars[pat[1]] = value
            else:
                scope.vars[pat[1]] = value
        elif k == 'pdef':
            self.bind(pat[1], self.eval(pat[2], scope) if value is UNDEF else value, scope, kind)
        elif k == 'parr':
            if not isinstance(value, (JArr, str)):
                raise Unmodeled('js-destructure')
            items = list(value)
            for i, p in enumerate(pat[1]):
                if p is None:
                    continue
                if p[0] == 'prest':
                    self.bind(p[1], JArr(items[i:]), scope, kind)
                else:
                    self.bind(p, items[i] if i < len(items) else UNDEF, scope, kind)
        elif k == 'pobj':
            if not isinstance(value, JObj):
                raise Unmodeled('js-destructure')
            used = set()
            for pr in pat[1]:
                if pr[0] == 'rest':
                    self.bind(pr[2], JObj({a: b for a, b in value.items() if a not in used}), scope, kind)
                    continue
                key = to_str(self.eval(pr[1], scope)) if pr[3] else pr[1]
                used.add(key)
                self.bind(pr[2], value.get(key, UNDEF), scope, kind)
        elif k in ('mem', 'idx'):
            self.assign_member(pat, value, scope)
        else:
            raise Unmodeled('js-pattern')

    def clear_rules(self, st, scope):
        """`while (s.cssRules.length) s.deleteRule(0);`, the cleanup that empties a sheet: how many rules there are is a fact of the library, so the loop is one op of the runner (``rclear``).
        True when the statement is that loop."""
        cond, body = self.nonzero_test(st[1]), st[2]
        if body[0] == 'block' and len(body[1]) == 1:
            body = body[1][0]
        if not (cond[0] == 'mem' and cond[2] == 'length' and cond[1][0] == 'mem' and cond[1][2] == 'cssRules' and body[0] == 'expr' and body[1][0] == 'call'):
            return False
        call = body[1]
        if call[1] != ('mem', cond[1][1], 'deleteRule', False) or call[2] != [('num', 0.0)]:
            return False
        sheet = self.eval(cond[1][1], scope)
        if not (isinstance(sheet, HostObj) and sheet.kind == 'sheet'):   # (a sheet that is not there throws in the runner as in the page)
            return False
        self.emit('rclear', sheet.name)
        return True

    @staticmethod
    def nonzero_test(cond):
        """`x > 0` of a length is `x`."""
        return cond[2] if cond[0] == 'bin' and cond[1] == '>' and cond[3] == ('num', 0.0) else cond

    def clear_declaration(self, st, scope):
        """`while (d.length) d.removeProperty(d.item(0));`, which empties a declaration block: one op of the runner (``sclear``), as ``rclear`` is for a sheet."""
        cond, body = self.nonzero_test(st[1]), st[2]
        if body[0] == 'block' and len(body[1]) == 1:
            body = body[1][0]
        if not (cond[0] == 'mem' and cond[2] == 'length' and cond[1][0] == 'id' and body[0] == 'expr' and body[1][0] == 'call'):
            return False
        target = cond[1]
        if body[1] != ('call', ('mem', target, 'removeProperty', False), [('call', ('mem', target, 'item', False), [('num', 0.0)], False)], False):
            return False
        style = self.eval(target, scope)
        if not isinstance(style, HostStyle) or style.computed:
            return False
        self.emit('sclear', style.name)
        return True

    LAYOUT_FLUSHES = frozenset(('offsetTop', 'offsetLeft', 'offsetWidth', 'offsetHeight'))

    def layout_flush(self, e, scope):
        """`document.body.offsetTop;`, a statement that reads a used geometry and drops it: the page does it to bring the styles up to date, which is a style change event of the element and
        needs no layout (the runner reads a computed value and drops it)."""
        if not (e[0] == 'mem' and e[2] in self.LAYOUT_FLUSHES and not e[3]):
            return False
        el = self.eval(e[1], scope)
        if not isinstance(el, HostElem) or el.nullable:
            raise Unmodeled('dom-element-' + e[2])
        self.emit('flushdoc')
        return True

    # ---- statements ----
    def exec(self, st, scope):
        self.tick()
        k = st[0]
        if k == 'expr' and self.layout_flush(st[1], scope):
            pass
        elif k == 'expr':
            v = self.eval(st[1], scope)
            if isinstance(v, Rt) and self.ops and self.ops[-1][0] == 'sattr' and self.ops[-1][1] == v.reg and len(self.ops[-1]) == 4:
                # a read of a style whose value the statement drops: it brings the style up to date (a style change event) and asserts nothing, so it needs no layout
                self.ops[-1] = self.ops[-1] + ('flush',)
        elif k == 'var':
            for target, init in st[2]:
                if init is None:
                    if st[1] == 'var' and target[0] == 'pid' and scope.lookup(target[1]) is not None:
                        continue
                    self.bind(target, UNDEF, scope, st[1])
                else:
                    v = self.eval(init, scope)
                    if isinstance(v, Func) and v.name is None and target[0] == 'pid':
                        v.name = target[1]
                        self.funcs.setdefault(target[1], v.node[2])
                    self.bind(target, v, scope, st[1])
        elif k == 'fdecl':
            pass
        elif k == 'ret':
            raise ReturnSignal(UNDEF if st[1] is None else self.eval(st[1], scope))
        elif k == 'if':
            test, negate = st[1], False
            if isinstance(test, tuple) and test[0] == 'un' and test[1] == '!':
                test, negate = test[2], True
            v = self.eval(test, scope)
            if isinstance(v, Rt) and not v.made and not self.guard_allowed(st):
                v = self.reveal(v)   # a branch that leaves something behind (a `return`, a variable, a registration): which way the page goes is CSS_CSSOM_SCRIPT_REVEALS
            if (isinstance(v, (HostElem, HostObj)) and v.nullable) or isinstance(v, Rt):
                self.exec_guarded(st, v, negate, scope)
            else:
                taken = truthy(v)
                if negate:
                    taken = not taken
                if taken:
                    self.exec(st[2], scope)
                elif st[3] is not None:
                    self.exec(st[3], scope)
        elif k == 'block':
            inner = Scope(scope)
            self.hoist(st[1], inner)
            for s in st[1]:
                self.exec(s, inner)
        elif k == 'for':
            self.exec_for(st, scope)
        elif k == 'forof':
            it = self.eval(st[3], scope)
            if isinstance(it, str):
                if any(ord(c) > 0xFFFF for c in it):
                    raise Unmodeled('utf16-string-index')
                seq = list(it)
            elif isinstance(it, JArr):
                seq = list(it)
            elif isinstance(it, JSet):
                seq = list(it.items)
            elif isinstance(it, (HostFmap, HostFmapIterator)):
                seq = list(fmap_entries(self, it if isinstance(it, HostFmap) else it.fm))
            elif isinstance(it, JObj) and it.get('__entries__') is not None:
                seq = list(it['__entries__'])
            elif isinstance(it, Rt) and it.kind == 'T' and it.count is not None:
                seq = []
                for i in range(it.count):
                    r = self.new_reg()
                    self.emit('yidx', r, operand(it), str(i))
                    seq.append(Rt(r, 'T'))   # the items of a list the page wrote: each one is read at its index
            elif isinstance(it, HostList) and it.kind == 'static' and it.known is not None:
                seq = [list_get(self, it, str(i), False) for i in range(len(it.known))]   # the elements the markup has, each one an `elem` of the list at its index
            else:
                raise Unmodeled('js-iterate-nonarray' if not isinstance(it, HostList) else 'dom-iterate-nodelist')
            for v in seq:
                self.tick()
                inner = Scope(scope)
                self.bind(st[2], v, inner, st[1] or 'assign')
                try:
                    self.exec(st[4], inner)
                except ContinueSignal:
                    continue
                except BreakSignal:
                    break
        elif k == 'forin':
            o = self.eval(st[3], scope)
            if isinstance(o, JObj):
                keys = list(o.keys())
            elif isinstance(o, JArr):
                keys = [str(i) for i in range(len(o))]
            else:
                raise Unmodeled('js-iterate-nonarray')
            for key in keys:
                self.tick()
                inner = Scope(scope)
                self.bind(st[2], key, inner, st[1] or 'assign')
                try:
                    self.exec(st[4], inner)
                except ContinueSignal:
                    continue
                except BreakSignal:
                    break
        elif k == 'while' and (self.clear_rules(st, scope) or self.clear_declaration(st, scope)):
            pass
        elif k == 'while':
            while self.truth(self.eval(st[1], scope)):
                self.tick()
                try:
                    self.exec(st[2], scope)
                except ContinueSignal:
                    continue
                except BreakSignal:
                    break
        elif k == 'dowhile':
            while True:
                self.tick()
                try:
                    self.exec(st[1], scope)
                except ContinueSignal:
                    pass
                except BreakSignal:
                    break
                if not self.truth(self.eval(st[2], scope)):
                    break
        elif k == 'break':
            raise BreakSignal()
        elif k == 'continue':
            raise ContinueSignal()
        elif k == 'throw':
            v = self.eval(st[1], scope)
            if isinstance(v, JObj) and v.get('__try_error__') is True:
                raise TryRethrow()   # `throw e` of the catch clause of a runtime `try`: what the body threw is the test's failure
            raise JSThrow(v)
        elif k == 'try':
            self.exec_try(st, scope)
        elif k == 'empty':
            pass
        elif k == 'unsup':
            raise Unmodeled(st[1])
        else:
            raise Unmodeled('js-statement-' + k)

    def guard_safe(self, node, declared, depth=0):
        """Whether the statements can be run on a condition the program decides at run time: they leave nothing behind that the evaluator would have to know (no assignment to a variable of the
        page, no `var`, no way out of the block, no test) and call only functions that are as harmless."""
        if depth > 6:
            return False
        if isinstance(node, list):
            return all(self.guard_safe(x, declared, depth) for x in node)
        if not isinstance(node, tuple):
            return True
        k = node[0]
        if self.allow_loops and k == 'func':
            # a function written inside the guarded statements returns to its caller there; what it writes outside itself is looked at as the rest is
            self.allow_loops = False
            try:
                return all(self.guard_safe(x, declared | set(self.func_locals(node)), depth) for x in node[2] if not (isinstance(x, tuple) and x[0] == 'ret')) if isinstance(node[2], list) else True
            finally:
                self.allow_loops = True
        if k in ('ret', 'break', 'continue', 'throw', 'try', 'fdecl', 'unsup', 'forof', 'forin', 'for', 'while', 'dowhile', 'switch') and not (self.allow_loops and k in ('forof', 'forin', 'for')):
            if not (k == 'throw' and getattr(self, 'allow_throw', False)):
                return False
        if k == 'var' and node[1] == 'var':
            return False
        if k in ('asg', 'upd'):
            t = node[2] if k == 'asg' else node[3]
            if isinstance(t, tuple) and t[0] in ('pid', 'parr', 'pobj'):
                if any(n not in declared for n in pattern_names(t)):
                    return False
        if k == 'call':
            callee = node[1]
            # a method that changes a JavaScript array the page made outside the block (`displays.push(display)` under `if (CSS.supports(...))`) leaves behind what the evaluator would have
            # to know, as an assignment to a variable of the page does: the tests the loops over that array make are as many as the guard lets through, which only the browsers know
            if isinstance(callee, tuple) and callee[0] == 'mem' and callee[2] in ARRAY_MUTATORS and not (isinstance(callee[1], tuple) and callee[1][0] == 'id' and (callee[1][1] in declared or (self.block_depth and callee[1][1] in self.block_cells))):
                return False   # (an array of the page that a listener's block pushes onto is a cell the runner keeps: the push is an op that the guard runs or skips)
            if isinstance(callee, tuple) and callee[0] == 'id':
                if callee[1] in ('test', 'setup', 'add_completion_callback', 'done'):
                    return False
                fn = self.funcs.get(callee[1]) if callee[1] not in NATIVE_HELPERS else None   # (a helper the runner performs is not the page's JavaScript)
                if fn is not None:
                    inner = set()
                    declared_names(fn, inner)
                    if not self.guard_safe(fn, inner, depth + 1):
                        return False
        return all(self.guard_safe(x, declared, depth) for x in node[1:] if isinstance(x, (tuple, list)))

    @classmethod
    def member_roots(cls, node):
        """The variables whose members the statements assign (`a.b = c`, `a['b'][0] += 1`)."""
        out = set()
        if isinstance(node, list):
            for x in node:
                out |= cls.member_roots(x)
        elif isinstance(node, tuple):
            if node and node[0] in ('asg', 'upd'):
                t = node[2] if node[0] == 'asg' else node[3]
                if isinstance(t, tuple) and t[0] in ('mem', 'idx'):
                    while isinstance(t, tuple) and t[0] in ('mem', 'idx'):
                        t = t[1]
                    if isinstance(t, tuple) and t[0] == 'id':
                        out.add(t[1])
            for x in node[1:]:
                if isinstance(x, (tuple, list)):
                    out |= cls.member_roots(x)
        return out

    def guard_allowed(self, st):
        """Whether exec_guarded() can write the `if` as ops: its statements leave nothing behind that the evaluator would have to know."""
        declared = set()
        declared_names(st[2], declared)
        if st[3] is not None:
            declared_names(st[3], declared)
        return self.guard_safe([st[2]] + ([st[3]] if st[3] is not None else []), declared)

    @staticmethod
    def func_locals(node):
        return [n for p in node[1] for n in pattern_names(p[1] if p[0] == 'prest' else p)]

    def exec_guarded(self, st, v, negate, scope):
        """`if (x)` where x is a node that may not exist or a value only the library knows: the statements become ops that the runner runs or skips by whether the node is there."""
        declared = set()
        declared_names(st[2], declared)
        if st[3] is not None:
            declared_names(st[3], declared)
        if not self.guard_safe([st[2]] + ([st[3]] if st[3] is not None else []), declared):
            raise Unmodeled('host-node-may-be-null' if isinstance(v, (HostElem, HostObj)) else 'computed-value-expression')
        for blk in [st[2]] + ([st[3]] if st[3] is not None else []):
            for root in self.member_roots(blk):
                held = scope.lookup(root) if root not in declared else None
                if held is not None and isinstance(held.vars.get(root), (JObj, JArr)):
                    # an object or an array of the page that the guarded statements write into (`tests['x'] = 'y'` under `if (CSS.supports(..))`): what it holds afterwards is the library's to say,
                    # and the evaluator, which reads it later, has no way to hold both
                    raise Unmodeled('computed-value-expression')
        self.emit('iffalse' if negate else 'iftrue', operand(v))
        self.guard_depth += 1
        try:
            self.exec(st[2], scope)
            if st[3] is not None:
                self.emit('else')
                self.exec(st[3], scope)
        finally:
            self.guard_depth -= 1
        self.emit('endif')

    @classmethod
    def pure_reference(cls, e):
        """Whether an expression is a variable or a chain of members of variables (`p`, `a.ready`): reading it makes no op and has no effect."""
        return isinstance(e, tuple) and (e[0] == 'id' or (e[0] == 'mem' and not e[3] and cls.pure_reference(e[1])))

    @staticmethod
    def rejection_pattern(blk):
        """The expression of a block that is exactly `await <p>; assert_unreached(...)` (the try of a test that expects a promise to reject), else None."""
        if isinstance(blk, tuple) and blk[0] == 'block' and len(blk[1]) == 2:
            first, second = blk[1]
            if first[0] == 'expr' and first[1][0] == 'await' and second[0] == 'expr' and second[1][0] == 'call' and second[1][1] == ('id', 'assert_unreached'):
                return first[1][1]
        return None

    def exec_expected_rejection(self, subject, param, handler, scope):
        """`try { await p; assert_unreached(...); } catch (err) { ... }` where p is a promise of an Animation: the wait is the runner's (``pwait``), which fails the test if the promise is fulfilled and puts
        the name of the rejection in a register; the handler runs with `err` bound to an object that has it. (A promise that is fulfilled is a failure of the test, as the assert_unreached is.)"""
        r = self.new_reg()
        p = self.loop.wait_promise('hostpromise', host=subject, expect='rej', reg=r)
        self.loop.await_value(p)
        inner = Scope(scope)
        if param is not None:
            self.bind(param, JObj(name=Rt(r, 's')), inner, 'let')
        self.exec(handler, inner)

    def thrown_flags(self, handler, param, scope):
        """The variables of a catch clause that does nothing but set to true variables that are false (`let threw = false; try { .. } catch { threw = true; }`); None for any other clause."""
        if self.try_depth or self.guard_depth or not (isinstance(handler, tuple) and handler[0] == 'block' and handler[1]):
            return None
        names = []
        for st in handler[1]:
            if not (st[0] == 'expr' and st[1][0] == 'asg' and st[1][1] == '=' and st[1][2][0] == 'pid' and st[1][3] in (('lit', True), ('id', 'true'))):
                return None
            held = scope.lookup(st[1][2][1])
            if held is None or held.vars[st[1][2][1]] is not False:
                return None
            names.append(st[1][2][1])
        return names

    def exec_try(self, st, scope):
        _, blk, param, handler, fin = st
        subject = self.rejection_pattern(blk) if handler is not None and fin is None else None
        if subject is not None and self.pure_reference(subject):   # an expression with no effect of its own: it is evaluated again if the promise is not an Animation's
            promise = self.eval(subject, scope)
            if isinstance(promise, HostPromise):
                self.exec_expected_rejection(promise, param, handler, scope)
                return
        try:
            try:
                self.try_depth += 1
                n0 = len(self.ops)
                try:
                    self.exec(blk, scope)
                finally:
                    self.try_depth -= 1
                if len(self.ops) > n0:
                    # ops that the runner performs can throw at run time: the statements are the runner's to run, skipping what follows the first that throws, and the catch clause can only be empty,
                    # since whether it runs is not known here
                    declared = set()
                    declared_names(blk, declared)
                    if handler is None or fin is not None or not self.guard_safe(blk, declared):
                        raise Unmodeled('host-op-in-try')
                    flags = self.thrown_flags(handler, param, scope)
                    if flags:
                        # `catch { threw = true; }`: the flag is whether the body threw, which the runner says (``try R``)
                        r = self.new_reg()
                        self.ops.insert(n0, ('try', r))
                        self.emit('endtry')
                        for name in flags:
                            self.bind(('pid', name), Rt(r, 'b'), scope, 'assign')
                        return
                    if handler != ('block', []):
                        # a catch clause that does something: the runner says whether the body threw (``try R``), and the clause is the ops under that register
                        self.allow_throw = True
                        try:
                            safe = not self.try_depth and self.guard_safe(handler, declared)
                        finally:
                            self.allow_throw = False
                        if not safe:
                            raise Unmodeled('host-op-in-try')
                        r = self.new_reg()
                        self.ops.insert(n0, ('try', r))
                        self.emit('endtry')
                        self.emit('iftrue', 'r:' + r)
                        self.guard_depth += 1
                        try:
                            inner = Scope(scope)
                            if param is not None:
                                self.bind(param, JObj(message=UNDEF, name='Error', __try_error__=True), inner, 'let')
                            try:
                                self.exec(handler, inner)
                            except TryRethrow:
                                self.emit('rethrow')
                        finally:
                            self.guard_depth -= 1
                        self.emit('endif')
                        return
                    self.ops.insert(n0, ('try',))
                    self.emit('endtry')
            except (JSThrow,) as t:
                if handler is None:
                    raise
                inner = Scope(scope)
                if param is not None:
                    self.bind(param, t.value if not isinstance(t, AssertFail) else JObj(message=t.value, name='AssertionError'), inner, 'let')
                self.exec(handler, inner)
        finally:
            if fin is not None:
                self.exec(fin, scope)

    def exec_for(self, st, scope):
        _, init, test, update, body = st
        loop = Scope(scope)
        names = []
        if init is not None:
            self.exec(init, loop)
            if init[0] == 'var' and init[1] in ('let', 'const'):
                names = [n for t, _ in init[2] for n in pattern_names(t)]
        while True:
            self.tick()
            if test is not None and not self.truth(self.eval(test, loop)):
                break
            # a fresh binding of the loop's variables for each iteration, so that a closure sees its own
            it = Scope(loop)
            for n in names:
                it.vars[n] = loop.vars[n]
            try:
                self.exec(body, it)
            except ContinueSignal:
                pass
            except BreakSignal:
                break
            for n in names:
                loop.vars[n] = it.vars[n]
            if update is not None:
                self.eval(update, loop)

    # ---- expressions ----
    def eval(self, e, scope):
        self.tick()
        k = e[0]
        m = getattr(self, 'e_' + k, None)
        if m is None:
            raise Unmodeled('js-expression-' + k)
        return m(e, scope)

    def e_num(self, e, scope):
        return float(e[1])

    def e_str(self, e, scope):
        return e[1]

    def e_lit(self, e, scope):
        return e[1]

    def e_paren(self, e, scope):
        return self.eval(e[1], scope)

    def e_this(self, e, scope):
        s = scope.lookup('this')
        return s.vars['this'] if s is not None else UNDEF

    def e_unsup(self, e, scope):
        raise Unmodeled(e[1])

    def e_await(self, e, scope):
        return self.loop.await_value(self.eval(e[1], scope))

    def e_regex(self, e, scope):
        return Regex(e[1])

    def concat(self, parts):
        """The string of the parts joined, a part that is a value only the library has (a register) as the runner writes it, any other as the page's value of it: ``scat``, whose result is a register
        that keeps the text of the constant parts (``Rt.lit``)."""
        ops, lit = [], []
        for x in parts:
            if isinstance(x, Rt) and x.kind == 'T':
                r = self.new_reg()
                self.emit('ycall', r, operand(x), 'toString')   # a Typed OM object in a string is its `toString()`
                x = Rt(r, 's')
            if isinstance(x, Rt):
                if x.kind not in ('s', 'sn', 'n', 'b', 'any'):
                    raise Unmodeled('computed-value-expression')
                ops.append(operand(x))
                lit.append(x.lit if x.lit is not None else ('' if x.kind in ('n', 'b') else None))
            else:
                t = to_str(x)
                ops.append('s:' + t)
                lit.append(t)
        r = self.new_reg()
        self.emit('scat', r, *ops)
        return Rt(r, 's', False, None if any(t is None for t in lit) else ''.join(lit))

    def e_tmpl(self, e, scope):
        out = [e[1][0]]
        vals = []
        for s, x in zip(e[1][1:], e[2]):
            v = self.eval(x, scope)
            vals.append(v)
        if any(isinstance(v, Rt) for v in vals):
            parts = [e[1][0]]
            for s, v in zip(e[1][1:], vals):
                parts.append(v)
                parts.append(s)
            return self.concat([p for p in parts if not (isinstance(p, str) and p == '')])
        for s, v in zip(e[1][1:], vals):
            out.append(to_str(v))
            out.append(s)
        r = ''.join(out)
        if len(r) > MAX_STRING:
            raise Unmodeled('string-limit')
        return r

    def e_id(self, e, scope):
        name = e[1]
        s = scope.lookup(name)
        if s is not None:
            if name in self.tainted and s is self.glob:
                raise Unmodeled('state-of-an-unmodeled-test')
            v = s.vars[name]
            if isinstance(v, HostCell) and v.kind == 'n':
                r = self.new_reg()
                self.emit('cget', r, v.name)
                return Rt(r, 'n')
            return v
        if name in self.ids:
            self.need_dom()
            n = self.new_node('e')
            self.emit('elem', n, 'byid', name)
            return HostElem(n)
        if name in CTOR_NAMES or name in TYPED_CLASSES:
            return HostCtor(name)
        if name == 'Reflect':
            raise Unmodeled('binding-reflection')   # property descriptors, prototypes and own keys of a script object: facts of a script binding, which the library does not have
        raise Unmodeled(('host-global-' if name[:1].isupper() or name in ('CSS', 'document', 'navigator', 'location') else 'js-reference-error-') + name)

    def e_arr(self, e, scope):
        out = JArr()
        for x in e[1]:
            if x is None:
                out.append(UNDEF)
            elif x[0] == 'spread':
                v = self.eval(x[1], scope)
                if isinstance(v, (JArr, str)):
                    out.extend(list(v))
                elif isinstance(v, (HostFmap, HostFmapIterator)):
                    out.extend(fmap_entries(self, v if isinstance(v, HostFmap) else v.fm))
                elif isinstance(v, Rt) and v.kind == 'T' and len(e[1]) == 1:
                    # `[...typed]`: the items the iteration gives, as an array of the runner's
                    r = self.new_reg()
                    self.emit('yiter', r, operand(v))
                    return Rt(r, 'T')
                else:
                    raise Unmodeled('js-spread')
            else:
                out.append(self.eval(x, scope))
        return out

    def e_obj(self, e, scope):
        out = JObj()
        for kind, key, val, computed in e[1]:
            if kind == 'spread':
                v = self.eval(val, scope)
                if isinstance(v, JObj):
                    out.update(v)
                elif v is None or v is UNDEF:
                    pass
                else:
                    raise Unmodeled('js-spread')
                continue
            if kind in ('get', 'set'):
                raise Unmodeled('js-accessor')
            kk = to_str(self.eval(key, scope)) if computed else key
            v = self.eval(val, scope)
            if isinstance(v, Func) and v.name is None:
                v.name = kk
            out[kk] = v
        return out

    def e_func(self, e, scope):
        f = Func(e, scope)
        return f

    def e_seq(self, e, scope):
        v = UNDEF
        for x in e[1]:
            v = self.eval(x, scope)
        return v

    # the ops that only ask: evaluating an operand that makes none but these changes nothing, so it can be made whether or not the page would reach it
    PURE_OPS = frozenset(('cmp', 'not', 'select', 'scat', 'smeth', 'pint', 'csssupports', 'csssupportsc', 'csssupportsv', 'rattr', 'rlen', 'getattr', 'style', 'elem', 'sattr', 'sget', 'scss', 'shas'))

    def pure_operand(self, expr, scope):
        """The value of an operand that the page evaluates only on one side of a value the library has: made here either way, which is the same only if it asks and does nothing else."""
        n0 = len(self.ops)
        v = self.eval(expr, scope)
        if any(op[0] not in self.PURE_OPS for op in self.ops[n0:]) or not isinstance(v, (Rt, str, float, bool)):
            raise Unmodeled('computed-value-expression')
        return v

    def select(self, test, a, b):
        """`test ? a : b` where the library has `test`: the runner picks (``select``)."""
        if self.try_depth:
            raise Unmodeled('computed-value-expression')
        def kind(x):
            return x.kind if isinstance(x, Rt) else 's' if isinstance(x, str) else 'b' if isinstance(x, bool) else 'n'
        r = self.new_reg()
        self.emit('select', r, operand(test), operand(a), operand(b))
        return Rt(r, kind(a) if kind(a) == kind(b) else 'any')

    def e_cond(self, e, scope):
        v = self.eval(e[1], scope)
        if isinstance(v, Rt) and v.kind in ('b', 's', 'any'):
            return self.select(v, self.pure_operand(e[2], scope), self.pure_operand(e[3], scope))
        return self.eval(e[2], scope) if self.truth(v) else self.eval(e[3], scope)

    def e_log(self, e, scope):
        op = e[1]
        a = self.eval(e[2], scope)
        if op in ('&&', '||') and isinstance(a, Rt) and a.kind in ('b', 's', 'any'):
            b = self.pure_operand(e[3], scope)
            return self.select(a, b, a) if op == '&&' else self.select(a, a, b)
        if op == '&&':
            return self.eval(e[3], scope) if truthy(a) else a
        if op == '||':
            if isinstance(a, HostElem) and a.nullable and self.pure_reference(e[3]):
                # `container.querySelector('.target') || container`: which of the two the page goes on with is a fact of the document, so the runner picks it (``elem R or A B``); the second operand is read
                # either way, which a variable does without effect
                b = self.eval(e[3], scope)
                if isinstance(b, HostElem):
                    n = self.new_node('e')
                    self.emit('elem', n, 'or', a.name, b.name)
                    return HostElem(n, b.nullable)
                return a if truthy(a) else b
            return a if truthy(a) else self.eval(e[3], scope)
        if isinstance(a, Rt):
            raise Unmodeled('computed-value-expression')
        return self.eval(e[3], scope) if (a is None or a is UNDEF) else a

    def e_un(self, e, scope):
        op = e[1]
        if op == 'typeof' and e[2][0] == 'id' and e[2][1] not in self.names_in(scope, e[2][1]):
            return 'undefined'
        v = self.eval(e[2], scope)
        if op == '!':
            if isinstance(v, Rt):
                if v.kind not in ('b', 'any'):
                    raise Unmodeled('computed-value-expression')
                r = self.new_reg()
                self.emit('not', r, 'r:' + v.reg)
                return Rt(r, 'b')
            return not truthy(v)
        if op in ('-', '+') and isinstance(v, Rt):
            if v.kind != 'n':
                raise Unmodeled('computed-value-expression')
            if op == '+':
                return v
            r = self.new_reg()
            self.emit('calc', r, '*', operand(v), 'n:-1')   # -x is x * -1 for every number, a zero and a NaN included
            return Rt(r, 'n', v.time)
        if op == '-':
            return -to_num(v)
        if op == '+':
            return to_num(v)
        if op == '~':
            return float(~int(to_num(v)) & 0xFFFFFFFF if False else ~to_int32(to_num(v)))
        if op == 'typeof':
            return typeof(v)
        if op == 'void':
            return UNDEF
        raise Unmodeled('js-unary-' + op)

    def names_in(self, scope, name):
        s = scope.lookup(name)
        if s is not None:
            return [name]
        if name in self.ids:
            return [name]
        return []

    def e_bin(self, e, scope):
        op = e[1]
        a = self.eval(e[2], scope)
        b = self.eval(e[3], scope)
        if op == 'instanceof':
            if isinstance(a, HostObj) and isinstance(b, HostCtor):
                r = self.new_reg()
                self.emit('rinst', r, a.name, b.name)
                return Rt(r, 'b')
            if isinstance(a, HostStyle) and not a.computed and isinstance(b, HostCtor) and b.name == 'CSSFunctionDescriptors':
                r = self.new_reg()
                self.emit('sinst', r, a.name, b.name)
                return Rt(r, 'b')
            if isinstance(a, Rt) and a.kind == 'T' and a.cls and isinstance(b, HostCtor) and b.name in TYPED_CLASSES:
                return typed_is_a(a.cls, b.name)   # the class the page made it with is the answer
            if isinstance(a, Rt) and a.kind == 'T' and isinstance(b, HostCtor) and b.name in TYPED_CLASSES:
                r = self.new_reg()
                self.emit('yinst', r, operand(a), b.name)
                return Rt(r, 'b')
            raise Unmodeled('js-instanceof')
        if op in ('===', '!==', '==', '!=') and (isinstance(a, (HostElem, HostObj)) or isinstance(b, (HostElem, HostObj))) and not isinstance(a, Rt) and not isinstance(b, Rt) and a is not b:
            # whether two lookups found the same element is a fact of the document, not of the page: the runner compares the nodes
            if not all(isinstance(x, (HostElem, HostObj)) or x is None or x is UNDEF for x in (a, b)):
                raise Unmodeled('host-element-compared-with-value')
            r = self.new_reg()
            self.emit('cmp', r, {'===': 'eq', '!==': 'ne', '==': 'leq', '!=': 'lne'}[op], operand(a), operand(b))
            return Rt(r, 'b')
        if op in ('===', '!==', '==', '!=') and ((isinstance(a, Rt) and a.made and (b is UNDEF or b is None)) or (isinstance(b, Rt) and b.made and (a is UNDEF or a is None))):
            return op in ('!==', '!=')   # an object a constructor made is neither undefined nor null
        if isinstance(a, Rt) or isinstance(b, Rt):
            if op in ('===', '!==') and any(isinstance(x, Rt) and x.kind in ('s', 'n', 'b') for x in (a, b)) and any(isinstance(x, (JObj, JArr, Func, Native)) for x in (a, b)):
                # a string, a number or a boolean is never identical to an object of the page (`isNeutralKeyframe(value)` compares a keyframe's value with the object that stands for no value)
                return op == '!=='
            if op in ('===', '!==', '==', '!='):
                r = self.new_reg()
                if op in ('==', '!=') and not (isinstance(a, (str, float, bool)) and isinstance(b, (str, float, bool))) and False:
                    raise Unmodeled('computed-value-expression')
                if self.try_depth:
                    pass
                self.emit('cmp', r, {'===': 'eq', '!==': 'ne', '==': 'leq', '!=': 'lne'}[op], operand(a), operand(b))
                return Rt(r, 'b')
            if op == '+' and (is_string_like(a) or is_string_like(b)):
                # a string with a value only the library has in it: the runner makes the text (``scat``), a number as ECMAScript writes it
                return self.concat([a, b])
            if op in ('<', '>', '<=', '>=') and all(isinstance(x, float) or (isinstance(x, Rt) and x.kind in ('n', 'T')) for x in (a, b)):   # (a `T` is the member of a typed object, which is a number when it is compared)
                r = self.new_reg()
                self.emit('cmp', r, {'<': 'lt', '>': 'gt', '<=': 'le', '>=': 'ge'}[op], operand(a), operand(b))
                return Rt(r, 'b')
            if op in ('-', '*', '/') and all(isinstance(x, float) or (isinstance(x, Rt) and x.kind in ('n', 'T')) for x in (a, b)) and not all(is_number_like(x) for x in (a, b)):
                r = self.new_reg()
                self.emit('calc', r, op, operand(a), operand(b))   # (a member of a typed object that the page divides or multiplies is a number)
                return Rt(r, 'n')
            if op in ('+', '-', '*', '/') and all(is_number_like(x) for x in (a, b)):
                # a number the library gave, or a time of the timeline, that the page does arithmetic on (`document.timeline.currentTime - 100 * MS_PER_SEC`, `av * 0.25` of a length that
                # `parseFloat(getComputedStyle(..))` read): the runner computes it (``calc``), as a number of the same kind
                r = self.new_reg()
                self.emit('calc', r, op, operand(a), operand(b))
                return Rt(r, 'n', any(isinstance(x, Rt) and x.time for x in (a, b)))
            raise Unmodeled('computed-value-expression')
        if op == '===':
            return strict_eq(a, b)
        if op == '!==':
            return not strict_eq(a, b)
        if op == '==':
            return loose_eq(a, b)
        if op == '!=':
            return not loose_eq(a, b)
        if op == '+':
            if isinstance(a, JArr) or isinstance(b, JArr) or isinstance(a, JObj) or isinstance(b, JObj):
                return to_str(a) + to_str(b)
            if isinstance(a, str) or isinstance(b, str):
                r = to_str(a) + to_str(b)
                if len(r) > MAX_STRING:
                    raise Unmodeled('string-limit')
                return r
            return to_num(a) + to_num(b)
        if op in ('<', '>', '<=', '>='):
            if isinstance(a, str) and isinstance(b, str):
                x, y = a, b
            else:
                x, y = to_num(a), to_num(b)
                if x != x or y != y:
                    return False
            return {'<': x < y, '>': x > y, '<=': x <= y, '>=': x >= y}[op]
        if op in ('-', '*', '/', '%', '**'):
            x, y = to_num(a), to_num(b)
            if op == '-':
                return x - y
            if op == '*':
                return x * y
            if op == '/':
                if y == 0:
                    if x == 0 or x != x:
                        return math.nan
                    return math.copysign(math.inf, x) * (math.copysign(1, y))
                return x / y
            if op == '%':
                if y == 0 or x != x or y != y or x in (math.inf, -math.inf):
                    return math.nan
                if y in (math.inf, -math.inf):
                    return x
                r = math.fmod(x, y)
                return r
            try:
                return float(x ** y)
            except (OverflowError, ZeroDivisionError):
                return math.inf
        if op in ('&', '|', '^', '<<', '>>', '>>>'):
            x, y = to_int32(to_num(a)), to_int32(to_num(b))
            if op == '&':
                return float(x & y)
            if op == '|':
                return float(x | y)
            if op == '^':
                return float(x ^ y)
            if op == '<<':
                return float(to_int32(float(x << (y & 31))))
            if op == '>>':
                return float(x >> (y & 31))
            return float((x & 0xFFFFFFFF) >> (y & 31))
        if op == 'in':
            if isinstance(b, JObj):
                return to_str(a) in b
            if isinstance(b, JArr):
                return to_str(a) in [str(i) for i in range(len(b))] or to_str(a) == 'length'
            if isinstance(b, HostStyle) and not isinstance(a, Rt):
                # whether the declaration object has the attribute (a property's camel-cased or dashed name): a fact of the library's property table
                r = self.new_reg()
                self.emit('shas', r, b.name, to_str(a))
                return Rt(r, 'b')
            raise Unmodeled('js-in-operator')
        raise Unmodeled('js-operator-' + op)

    def e_asg(self, e, scope):
        op, target, rhs = e[1], e[2], e[3]
        if op == '=':
            v = self.eval(rhs, scope)
            if isinstance(v, Func) and v.name is None and target[0] == 'pid':
                v.name = target[1]
            self.bind(target, v, scope, 'assign')
            return v
        base = {'+=': '+', '-=': '-', '*=': '*', '/=': '/', '%=': '%', '**=': '**', '<<=': '<<', '>>=': '>>', '>>>=': '>>>', '&=': '&', '|=': '|', '^=': '^'}.get(op)
        cur = self.read_target(target, scope)
        if base is None:
            lop = op[:-1]
            if lop == '&&' and not truthy(cur):
                return cur
            if lop == '||' and truthy(cur):
                return cur
            if lop == '??' and not (cur is None or cur is UNDEF):
                return cur
            v = self.eval(rhs, scope)
        else:
            v = self.e_bin(('bin', base, ('val', cur), ('val', self.eval(rhs, scope))), scope)
        self.bind(target, v, scope, 'assign')
        return v

    def e_val(self, e, scope):
        return e[1]

    def read_target(self, t, scope):
        if t[0] == 'pid':
            return self.e_id(('id', t[1]), scope)
        return self.eval(t, scope)

    def e_upd(self, e, scope):
        cur = to_num(self.read_target(e[3], scope))
        new = cur + (1.0 if e[1] == '++' else -1.0)
        self.bind(e[3], new, scope, 'assign')
        return new if e[2] else cur

    def assign_member(self, t, value, scope):
        obj = self.eval(t[1], scope)
        key = t[2] if t[0] == 'mem' else self.eval(t[2], scope)
        if isinstance(obj, JArr):
            if key == 'length':
                n = int(to_num(value))
                del obj[n:]
                obj.extend([UNDEF] * (n - len(obj)))
                return
            i = to_num(key) if not isinstance(key, str) else to_num(key)
            if i != i or i != int(i) or i < 0:
                raise Unmodeled('js-array-property')
            i = int(i)
            while len(obj) <= i:
                obj.append(UNDEF)
            obj[i] = value
        elif isinstance(obj, JObj):
            obj[to_str(key)] = value
        elif isinstance(obj, Rt) and obj.kind == 'T':
            typed_set(self, obj, key, value)
        elif isinstance(obj, Host):
            self.host_set(obj, to_str(key) if not isinstance(key, str) else key, value)
        elif isinstance(obj, Func):
            obj.props[to_str(key)] = value
        else:
            raise Unmodeled('js-assign-member')

    def e_mem(self, e, scope):
        obj = self.eval(e[1], scope)
        if isinstance(obj, HostParam) and not e[3]:
            raise Unmodeled('host-getParameters-element')   # the list may be shorter: the page's TypeError is the library's to say, and it does not model it
        if e[3] and isinstance(obj, HostObj) and obj.nullable:
            self.note_optional_chain()
        if e[3] and isinstance(obj, HostElem) and obj.nullable:
            raise Unmodeled('host-optional-chain')   # whether the chain stops is a fact of the document
        if e[3] and (obj is None or obj is UNDEF):
            return UNDEF
        return self.get(obj, e[2])

    def e_idx(self, e, scope):
        obj = self.eval(e[1], scope)
        if e[3] and isinstance(obj, HostElem) and obj.nullable:
            raise Unmodeled('host-optional-chain')
        if e[3] and isinstance(obj, HostObj) and obj.nullable:
            self.note_optional_chain()
        if e[3] and (obj is None or obj is UNDEF):
            return UNDEF
        key = self.eval(e[2], scope)
        if isinstance(obj, Rt) and obj.kind in ('s', 'sn') and not obj.time and (isinstance(key, float) or (isinstance(key, Rt) and key.kind == 'n')):
            # `result[0]`, `result[result.length - 1]`: the code unit at the index, or undefined (``smeth charat``)
            r = self.new_reg()
            self.emit('smeth', r, operand(obj), 'charat', operand(key))
            return Rt(r, 'any')
        if isinstance(key, Rt) and key.kind == 'n' and isinstance(obj, HostStyle):
            r = self.new_reg()
            self.emit('sitem', r, obj.name, 'r:' + key.reg)
            return Rt(r, 's')
        if isinstance(key, Rt) and key.kind == 'n' and isinstance(obj, HostSheetList) and obj.kind == 'doc' and not obj.root:
            n = self.new_node('o')
            self.emit('sheetat', n, 'r:' + key.reg, 'undefined')
            return HostObj(n, 'sheet')
        if isinstance(key, Rt) and key.kind == 'n' and isinstance(obj, HostRuleList):
            # `cssRules[cssRules.length - 1]`: the runner reads the index from the register
            n = self.new_node('o')
            self.emit('ruleat', n, obj.owner, 'r:' + key.reg, 'undefined')
            return HostObj(n, 'rule')
        if isinstance(key, Rt):
            raise Unmodeled('computed-value-expression')
        if isinstance(key, float):
            if isinstance(obj, (JArr, str)):
                i = key
                if i != int(i) or i < 0 or i >= len(obj):
                    return UNDEF
                if isinstance(obj, str) and any(ord(c) > 0xFFFF for c in obj):
                    raise Unmodeled('utf16-string-index')
                return obj[int(i)]
            key = js_num_str(key)
        return self.get(obj, to_str(key), numeric=isinstance(e[2], tuple) and False)

    def e_new(self, e, scope):
        name = e[1][1] if e[1][0] == 'id' else None
        args = self.eval_args(e[2], scope)
        if name == 'Array':
            n = int(to_num(args[0])) if len(args) == 1 and isinstance(args[0], float) else None
            return JArr([UNDEF] * n) if n is not None else JArr(args)
        if name == 'Object':
            return JObj()
        if name in ('Error', 'TypeError', 'RangeError'):
            return JObj(message=to_str(args[0]) if args else '', name=name)
        if name in TYPED_CLASSES:
            return typed_new(self, name, args)
        if name == 'CSSStyleSheet':
            self.need_dom()
            media, disabled = 'u:', 'b:false'
            if args and args[0] is not UNDEF:
                if not isinstance(args[0], JObj) or any(k not in ('media', 'disabled') for k in args[0]):
                    raise Unmodeled('js-new-CSSStyleSheet-options')
                if 'media' in args[0]:
                    if not isinstance(args[0]['media'], str):
                        raise Unmodeled('js-new-CSSStyleSheet-media')
                    media = 's:' + args[0]['media']
                if 'disabled' in args[0]:
                    disabled = 'b:' + ('true' if truthy(args[0]['disabled']) else 'false')
            n = self.new_node('o')
            self.emit('newsheet', n, media, disabled)
            return HostObj(n, 'sheet', False)
        if name == 'KeyframeEffect':
            self.need_dom()
            if not args:
                raise Unmodeled('new-KeyframeEffect-arguments')   # a TypeError of the page
            n = self.new_node('f')
            if isinstance(args[0], HostEffect):
                self.emit('ecopy', n, args[0].anim)
            elif args[0] is None or isinstance(args[0], HostElem):
                self.emit('enew', n, operand(args[0]), kf_json(args[1] if len(args) > 1 else UNDEF), options_json(args[2] if len(args) > 2 else UNDEF))
            else:
                raise Unmodeled('new-KeyframeEffect-target')
            return HostEffect(n)
        if name == 'Animation':
            self.need_dom()
            if len(args) > 2 or (args and args[0] is not None and args[0] is not UNDEF and not isinstance(args[0], HostEffect)):
                raise Unmodeled('new-Animation-arguments')
            timeline = 'u'
            if len(args) > 1:
                if args[1] is None:
                    timeline = 'n'
                elif isinstance(args[1], HostTimeline):
                    timeline = 'd'
                elif args[1] is not UNDEF:
                    raise Unmodeled('new-Animation-timeline')
            n = self.new_node('a')
            self.emit('animnew', n, operand(args[0]) if args and isinstance(args[0], HostEffect) else 'N:', timeline)
            return HostAnim(n)
        if name == 'Promise':
            return self.loop.new_promise(args[0] if args else UNDEF)
        if name == 'EventWatcher':
            return self.new_event_watcher(args)
        if name == 'Set' and (not args or args[0] is UNDEF or args[0] is None or isinstance(args[0], (JArr, JSet))):
            return JSet(list(args[0].items) if args and isinstance(args[0], JSet) else list(args[0]) if args and isinstance(args[0], JArr) else [])
        if name == 'Map':
            raise Unmodeled('js-map')
        raise Unmodeled('js-new-' + (name or 'expression'))

    def eval_args(self, args, scope):
        out = []
        for a in args:
            if a[0] == 'spread':
                v = self.eval(a[1], scope)
                if isinstance(v, (JArr, str)):
                    out.extend(list(v))
                else:
                    raise Unmodeled('js-spread')
            else:
                out.append(self.eval(a, scope))
        return out

    def e_call(self, e, scope):
        callee_node = e[1]
        if callee_node[0] in ('mem', 'idx'):
            obj = self.eval(callee_node[1], scope)
            if callee_node[3] and isinstance(obj, HostElem) and obj.nullable:
                raise Unmodeled('host-optional-chain')
            if callee_node[3] and isinstance(obj, HostObj) and obj.nullable:
                self.note_optional_chain()
            if callee_node[3] and (obj is None or obj is UNDEF):
                return UNDEF
            key = callee_node[2] if callee_node[0] == 'mem' else to_str(self.eval(callee_node[2], scope))
            fn = self.get(obj, key, for_call=True)
            if e[3] and (fn is None or fn is UNDEF):
                return UNDEF
            args = self.eval_args(e[2], scope)
            if isinstance(fn, BoundMethod):
                return fn.call(self, args)
            return self.call(fn, obj, args)
        fn = self.eval(callee_node, scope)
        if e[3] and (fn is None or fn is UNDEF):
            return UNDEF
        args = self.eval_args(e[2], scope)
        return self.call(fn, UNDEF, args)

    # ---- property access ----
    STRING_METHODS = {'trim': 's', 'trimStart': 's', 'trimEnd': 's', 'startsWith': 'b', 'endsWith': 'b', 'includes': 'b', 'indexOf': 'n'}

    def get(self, obj, key, for_call=False, numeric=False):
        if isinstance(obj, Rt) and obj.kind in ('s', 'sn', 'any') and not obj.time:
            # a method of String.prototype on a string the library gave: the runner makes the result (``smeth``), which is a register of its own. A string that may be null (`sn`) throws the page's
            # TypeError in the runner when it is.
            # a value of unknown type (`any`: a keyframe's value, a member the page reads) has these methods only if it is a string, and then the others (an array's `length`, `indexOf`, `includes`) are
            # not this class's: only the methods no other type has
            if obj.kind == 'any' and (key == 'length' or key in ('indexOf', 'includes')):
                raise Unmodeled('computed-value-expression')
            if key == 'length' and not for_call:
                r = self.new_reg()
                self.emit('smeth', r, operand(obj), 'length')
                return Rt(r, 'n')
            if for_call and key == 'toString' and obj.kind == 's':
                return BoundMethod(lambda i, args, obj=obj: obj)
            if for_call and key == 'replace':
                def strip(i, args, obj=obj):
                    if len(args) == 2 and isinstance(args[0], Regex) and args[0].source == '\\s' and args[0].glob and args[1] == '':
                        r = i.new_reg()
                        i.emit('smeth', r, operand(obj), 'stripws')   # `s.replace(/\s/g, '')`: every white space and line terminator taken out
                        return Rt(r, 's')
                    return get_string_member(i, i.reveal(obj), 'replace', True).call(i, args)
                return BoundMethod(strip)
            if for_call and key in ('split', 'match'):
                # the page takes the string apart with a function of its own: the string is one the control flow depends on (reveal)
                return BoundMethod(lambda i, args, obj=obj, key=key: get_string_member(i, i.reveal(obj), key, True).call(i, args))
            if key in ('slice', 'substr', 'substring', 'toLowerCase', 'toUpperCase') and for_call:
                def cut(i, args, obj=obj, key=key):
                    # `slice`, `substr` and `substring` with numbers the page knows, and the two case foldings, which take no argument
                    positions = key in ('slice', 'substr', 'substring')
                    if (not positions and args) or (positions and (len(args) > 2 or not all(isinstance(x, float) and x == int(x) for x in args))):
                        raise Unmodeled('computed-value-expression')
                    r = i.new_reg()
                    i.emit('smeth', r, operand(obj), key, *[operand(x) for x in args])
                    return Rt(r, 's')
                return BoundMethod(cut)
            if key in self.STRING_METHODS and for_call:
                kind = self.STRING_METHODS[key]
                def call(i, args, obj=obj, key=key, kind=kind):
                    want = 0 if key in ('trim', 'trimStart', 'trimEnd') else 1
                    if len(args) != want or (want and not (isinstance(args[0], str) or (isinstance(args[0], Rt) and args[0].kind in ('s', 'any')))):
                        raise Unmodeled('computed-value-expression')   # a position, or an argument the page has not folded: the method is the page's guess to fold
                    r = i.new_reg()
                    i.emit('smeth', r, operand(obj), key, *([operand(args[0])] if want else []))
                    return Rt(r, kind)
                return BoundMethod(call)
        if isinstance(obj, Rt) and obj.kind == 'T':
            return typed_get(self, obj, key, for_call)
        if isinstance(obj, Rt):
            raise Unmodeled('computed-value-expression')
        if obj is None or obj is UNDEF:
            raise JSThrow('Cannot read properties of %s (reading %s)' % (to_str(obj), key), 'TypeError')
        if isinstance(obj, Host):
            return self.host_get(obj, key, for_call)
        if isinstance(obj, str):
            return get_string_member(self, obj, key, for_call)
        if isinstance(obj, JSet):
            if key == 'size' and not for_call:
                return float(len(obj.items))
            if key == 'add':
                return BoundMethod(lambda i, args, o=obj: (o.add(args[0] if args else UNDEF), o)[1])
            if key == 'has':
                return BoundMethod(lambda i, args, o=obj: o.find(args[0] if args else UNDEF) >= 0)
            if key == 'delete':
                def delete(i, args, o=obj):
                    k = o.find(args[0] if args else UNDEF)
                    if k >= 0:
                        del o.items[k]
                    return k >= 0
                return BoundMethod(delete)
            if key == 'clear':
                return BoundMethod(lambda i, args, o=obj: (o.items.clear(), UNDEF)[1])
            if key in ('values', 'keys'):
                return BoundMethod(lambda i, args, o=obj: JArr(list(o.items)))
            if key == 'forEach':
                def each(i, args, o=obj):
                    for v in list(o.items):
                        i.call(args[0], UNDEF, [v, v, o])
                    return UNDEF
                return BoundMethod(each)
            return UNDEF
        if isinstance(obj, JArr):
            return get_array_member(self, obj, key, for_call)
        if isinstance(obj, JObj):
            if key in obj:
                return obj[key]
            if for_call:
                return get_object_member(self, obj, key)
            return UNDEF
        if isinstance(obj, float):
            return get_number_member(self, obj, key, for_call)
        if isinstance(obj, bool):
            raise Unmodeled('js-boolean-member')
        if isinstance(obj, Func):
            if key in obj.props:
                return obj.props[key]
            if key == 'name':
                return obj.name or ''
            if key == 'call':
                return BoundMethod(lambda i, args, f=obj: i.call(f, args[0] if args else UNDEF, args[1:]))
            if key == 'apply':
                def apply_fn(i, args, f=obj):
                    lst = args[1] if len(args) > 1 else JArr()
                    if not isinstance(lst, JArr) and lst is not UNDEF and lst is not None:
                        raise Unmodeled('js-apply-arguments')
                    return i.call(f, args[0] if args else UNDEF, list(lst) if isinstance(lst, JArr) else [])
                return BoundMethod(apply_fn)
            if key == 'bind':
                raise Unmodeled('js-bind')
            return UNDEF
        if isinstance(obj, ArrayFn):
            if key in ('apply', 'call'):
                def on_array(i, args, k=obj.key, how=key):
                    target = args[0] if args else UNDEF
                    if not isinstance(target, JArr):
                        raise Unmodeled('js-array-method-this')
                    rest = (list(args[1]) if len(args) > 1 and isinstance(args[1], JArr) else []) if how == 'apply' else list(args[1:])
                    if how == 'apply' and len(args) > 1 and not isinstance(args[1], JArr) and args[1] is not UNDEF and args[1] is not None:
                        raise Unmodeled('js-apply-arguments')
                    return get_array_member(i, target, k, True).call(i, rest)
                return BoundMethod(on_array)
            return UNDEF
        if isinstance(obj, JPromise):
            return self.loop.promise_member(obj, key)
        if isinstance(obj, Regex):
            if key == 'test':
                return BoundMethod(lambda i, args, r=obj: i.regex_test(r, args))
            raise Unmodeled('js-regexp')
        if isinstance(obj, Native):
            if obj.name == 'Object':
                return object_static(self, key)
            if obj.name == 'Array':
                return array_static(self, key)
            if obj.name == 'JSON':
                raise Unmodeled('js-json')
            if obj.name == 'Number':
                return number_static(self, key)
            if obj.name == 'String':
                return string_static(self, key)
            if obj.name == 'Promise':
                return self.loop.promise_static(key)
            return UNDEF
        raise Unmodeled('js-member')

    def host_get(self, h, key, for_call):
        from_host = HOST_GET.get(type(h))
        if from_host is None:
            raise Unmodeled('host-member')
        return from_host(self, h, key, for_call)

    def host_set(self, h, key, value):
        setter = HOST_SET.get(type(h))
        if setter is None:
            raise Unmodeled('host-assign')
        setter(self, h, key, value)


class ArrayFn:
    """An Array.prototype method taken off an array (``[].push``): ``apply`` and ``call`` give it the array to work on."""

    def __init__(self, key):
        self.key = key


class BoundMethod:
    def __init__(self, fn):
        self.fn = fn

    def call(self, interp, args):
        return self.fn(interp, args)


def to_int32(x):
    if x != x or x in (math.inf, -math.inf):
        return 0
    n = int(x) & 0xFFFFFFFF
    return n - (1 << 32) if n >= (1 << 31) else n


def pattern_names(p):
    if p is None:
        return []
    k = p[0]
    if k == 'pid':
        return [p[1]]
    if k == 'pdef':
        return pattern_names(p[1])
    if k == 'prest':
        return pattern_names(p[1])
    if k == 'parr':
        return [n for x in p[1] for n in pattern_names(x)]
    if k == 'pobj':
        return [n for pr in p[1] for n in pattern_names(pr[2])]
    return []


# ---- built-in members of the JavaScript values --------------------------------------------------------------------------------------

def need_str(v):
    return to_str(v)


def get_string_member(interp, s, key, for_call):
    if key == 'length':
        return float(len(s) + sum(1 for c in s if ord(c) > 0xFFFF))
    if not for_call:
        raise Unmodeled('js-string-member')
    if any(ord(c) > 0xFFFF for c in s) and key in ('slice', 'substring', 'substr', 'charAt', 'charCodeAt', 'indexOf', 'padStart', 'padEnd', 'split'):
        raise Unmodeled('utf16-string-index')

    def clamp(v, n, default):
        if v is UNDEF:
            return default
        x = to_num(v)
        if x != x:
            return 0
        x = int(x) if x not in (math.inf, -math.inf) else (n if x > 0 else -n)
        if x < 0:
            x = max(0, n + x)
        return min(x, n)
    table = {
        'toUpperCase': lambda a: s.upper(),
        'toLowerCase': lambda a: s.lower(),
        'trim': lambda a: s.strip(' \t\n\r\f\v ﻿'),
        'trimStart': lambda a: s.lstrip(' \t\n\r\f\v ﻿'),
        'trimEnd': lambda a: s.rstrip(' \t\n\r\f\v ﻿'),
        'slice': lambda a: s[clamp(a[0] if a else UNDEF, len(s), 0):clamp(a[1] if len(a) > 1 else UNDEF, len(s), len(s))],
        'substring': lambda a: substring(s, a),
        'substr': lambda a: substr(s, a),
        'charAt': lambda a: s[int(to_num(a[0]))] if a and 0 <= to_num(a[0]) < len(s) else '',
        'charCodeAt': lambda a: float(ord(s[int(to_num(a[0]))])) if a and 0 <= to_num(a[0]) < len(s) else math.nan,
        'indexOf': lambda a: float(s.find(to_str(a[0]), int(to_num(a[1])) if len(a) > 1 else 0)),
        'lastIndexOf': lambda a: float(s.rfind(to_str(a[0]))),
        'includes': lambda a: to_str(a[0]) in s,
        'startsWith': lambda a: s.startswith(to_str(a[0]), int(to_num(a[1])) if len(a) > 1 else 0),
        'endsWith': lambda a: s.endswith(to_str(a[0])),
        'repeat': lambda a: s * int(to_num(a[0])) if 0 <= to_num(a[0]) < 1e5 and len(s) * int(to_num(a[0])) < MAX_STRING else raise_(Unmodeled('string-limit')),
        'concat': lambda a: s + ''.join(to_str(x) for x in a),
        'toString': lambda a: s,
        'matchAll': lambda a: match_all(s, a),
        'valueOf': lambda a: s,
        'padStart': lambda a: pad(s, a, True),
        'padEnd': lambda a: pad(s, a, False),
        'split': lambda a: split_string(s, a),
        'replace': lambda a: replace_string(interp, s, a, False),
        'replaceAll': lambda a: replace_string(interp, s, a, True),
        'localeCompare': lambda a: float((s > to_str(a[0])) - (s < to_str(a[0]))),
        'match': lambda a: match_string(s, a),
        'normalize': lambda a: raise_(Unmodeled('js-normalize')),
        'at': lambda a: s[int(to_num(a[0]))] if a and -len(s) <= to_num(a[0]) < len(s) else UNDEF,
    }
    f = table.get(key)
    if f is None:
        raise Unmodeled('js-string-method')
    return BoundMethod(lambda i, args, f=f: f(args))


def raise_(e):
    raise e


def substring(s, a):
    n = len(s)

    def cl(v, d):
        if v is UNDEF:
            return d
        x = to_num(v)
        if x != x:
            return 0
        return int(min(max(x, 0), n)) if x not in (math.inf, -math.inf) else (n if x > 0 else 0)
    x, y = cl(a[0] if a else UNDEF, 0), cl(a[1] if len(a) > 1 else UNDEF, n)
    if x > y:
        x, y = y, x
    return s[x:y]


def substr(s, a):
    n = len(s)
    start = int(to_num(a[0])) if a else 0
    if start < 0:
        start = max(0, n + start)
    ln = int(to_num(a[1])) if len(a) > 1 and a[1] is not UNDEF else n - start
    return s[start:start + max(0, ln)]


def pad(s, a, start):
    n = int(to_num(a[0])) if a else 0
    fill = to_str(a[1]) if len(a) > 1 and a[1] is not UNDEF else ' '
    if n <= len(s) or fill == '':
        return s
    if n > MAX_STRING:
        raise Unmodeled('string-limit')
    need = n - len(s)
    p = (fill * (need // len(fill) + 1))[:need]
    return p + s if start else s + p


def match_string(s, a):
    """`String.prototype.match`: a regular expression (a string is read as one), the array of the match and its groups (an unmatched group is undefined) or, for a global expression, of every match;
    null for none. The `index`, `input` and `groups` members of the array are not modeled."""
    if not a or isinstance(a[0], (Rt, Host, Func, JObj, JArr)):
        raise Unmodeled('js-regexp')
    rx = a[0] if isinstance(a[0], Regex) else Regex('/' + (to_str(a[0]) if a[0] is not UNDEF else '(?:)') + '/')
    if rx.glob:
        found = [m.group(0) for m in rx.re.finditer(s)]
        return JArr(found) if found else None
    m = rx.re.search(s)
    if not m:
        return None
    return JArr([m.group(0)] + [UNDEF if g is None else g for g in m.groups()])


def match_all(s, a):
    """`s.matchAll(/re/g)`, run to its end: the match arrays in order (the iterator the page spreads at once)."""
    if not a or not isinstance(a[0], Regex) or not a[0].glob:
        raise Unmodeled('js-string-method')
    return JArr([JArr([m.group(0)] + [UNDEF if g is None else g for g in m.groups()]) for m in a[0].re.finditer(s)])


def split_string(s, a):
    if not a or a[0] is UNDEF:
        return JArr([s])
    if isinstance(a[0], Regex):
        raise Unmodeled('js-regexp')
    sep = to_str(a[0])
    parts = list(s) if sep == '' else s.split(sep)
    if len(a) > 1 and a[1] is not UNDEF:
        parts = parts[:int(to_num(a[1]))]
    return JArr(parts)


def replace_string(interp, s, a, everything):
    if len(a) < 2:
        raise Unmodeled('js-string-method')
    pat, rep = a[0], a[1]
    if isinstance(rep, (Func, Native)):
        if not isinstance(pat, Regex):
            raise Unmodeled('js-replace-function')

        def called(m):
            return to_str(interp.call(rep, UNDEF, [m.group(0)] + [UNDEF if g is None else g for g in m.groups()] + [float(m.start()), s]))
        return pat.re.sub(called, s, count=0 if pat.glob else 1)
    rep = to_str(rep)
    if re.search(r'\$[&1-9$`\']', rep):
        raise Unmodeled('js-replace-pattern')
    if isinstance(pat, Regex):
        count = 0 if pat.glob else 1
        return pat.re.sub(lambda m: rep, s, count=count)
    pat = to_str(pat)
    return s.replace(pat, rep) if everything else s.replace(pat, rep, 1)


def get_number_member(interp, x, key, for_call):
    if not for_call:
        raise Unmodeled('js-number-member')
    if key == 'toString':
        return BoundMethod(lambda i, a: js_num_str(x) if not a or a[0] is UNDEF or to_num(a[0]) == 10 else raise_(Unmodeled('js-number-radix')))
    if key == 'toFixed':
        def tf(i, a):
            d = int(to_num(a[0])) if a else 0
            if x != x or abs(x) >= 1e21:
                return js_num_str(x)
            from decimal import Decimal, ROUND_HALF_UP
            q = Decimal(x).quantize(Decimal(1).scaleb(-d), rounding=ROUND_HALF_UP)
            s = format(q, 'f')
            return '-' + s[1:] if s.startswith('-') and float(q) == 0 and x >= 0 else s
        return BoundMethod(tf)
    raise Unmodeled('js-number-method')


def get_object_member(interp, o, key):
    if key == 'hasOwnProperty':
        return BoundMethod(lambda i, a: to_str(a[0]) in o)
    if key == 'toString':
        return BoundMethod(lambda i, a: '[object Object]')
    return UNDEF


def get_array_member(interp, arr, key, for_call):
    if key == 'length':
        return float(len(arr))
    if re.fullmatch(r'\d+', key):
        i = int(key)
        return arr[i] if i < len(arr) else UNDEF
    if not for_call:
        if key in ARRAY_MUTATORS or key in ('slice', 'concat', 'indexOf', 'includes', 'join'):
            return ArrayFn(key)   # `[].push.apply(target, items)`: the method as a function of its own
        raise Unmodeled('js-array-member')

    def callback(a, n):
        if not a or not isinstance(a[0], (Func, Native)):
            raise Unmodeled('js-array-callback')
        return a[0]

    def each(a, interp_, fn_use):
        fn = callback(a, 0)
        out = []
        for i, v in enumerate(list(arr)):
            interp_.tick()
            out.append(fn_use(interp_.call(fn, UNDEF, [v, float(i), arr]), v, i))
        return out
    table = {
        'push': lambda i, a: (arr.extend(a), float(len(arr)))[1],
        'pop': lambda i, a: arr.pop() if arr else UNDEF,
        'shift': lambda i, a: arr.pop(0) if arr else UNDEF,
        'unshift': lambda i, a: (arr.__setitem__(slice(0, 0), a), float(len(arr)))[1],
        'join': lambda i, a: (to_str(a[0]) if a and a[0] is not UNDEF else ',').join('' if x is UNDEF or x is None else to_str(x) for x in arr),
        'toString': lambda i, a: to_str(arr),
        'slice': lambda i, a: JArr(arr[arr_idx(a, 0, len(arr), 0):arr_idx(a, 1, len(arr), len(arr))]),
        'concat': lambda i, a: JArr(list(arr) + [y for x in a for y in (x if isinstance(x, JArr) else [x])]),
        'includes': lambda i, a: any(same_value_zero(x, a[0]) for x in arr) if a else False,
        'indexOf': lambda i, a: next((float(j) for j, x in enumerate(arr) if a and strict_eq(x, a[0])), -1.0),
        'reverse': lambda i, a: (arr.reverse(), arr)[1],
        'forEach': lambda i, a: (each(a, i, lambda r, v, k: None), UNDEF)[1],
        'map': lambda i, a: JArr(each(a, i, lambda r, v, k: r)),
        'filter': lambda i, a: JArr([v for r, v in zip(each(a, i, lambda r, v, k: truthy(r)), list(arr)) if r]),
        'some': lambda i, a: any(each(a, i, lambda r, v, k: truthy(r))),
        'every': lambda i, a: all(each(a, i, lambda r, v, k: truthy(r))),
        'find': lambda i, a: next((v for r, v in zip(each(a, i, lambda r, v, k: truthy(r)), list(arr)) if r), UNDEF),
        'findIndex': lambda i, a: next((float(k) for k, r in enumerate(each(a, i, lambda r, v, k: truthy(r))) if r), -1.0),
        'flat': lambda i, a: JArr([y for x in arr for y in (x if isinstance(x, JArr) else [x])]),
        'flatMap': lambda i, a: JArr([y for r in each(a, i, lambda r, v, k: r) for y in (r if isinstance(r, JArr) else [r])]),
        'entries': lambda i, a: JObj(__entries__=[JArr([float(k), v]) for k, v in enumerate(arr)]),
        'reduce': lambda i, a: reduce_array(i, arr, a),
        'sort': lambda i, a: sort_array(i, arr, a),
        'at': lambda i, a: (arr[int(to_num(a[0]))] if -len(arr) <= to_num(a[0]) < len(arr) else UNDEF) if a else UNDEF,
        'fill': lambda i, a: (arr.__setitem__(slice(0, len(arr)), [a[0]] * len(arr)), arr)[1],
        'splice': lambda i, a: splice_array(arr, a),
    }
    f = table.get(key)
    if f is None:
        raise Unmodeled('js-array-method')
    return BoundMethod(f)


def same_value_zero(a, b):
    if isinstance(a, float) and isinstance(b, float) and a != a and b != b:
        return True
    return strict_eq(a, b)


def arr_idx(a, k, n, default):
    if len(a) <= k or a[k] is UNDEF:
        return default
    x = to_num(a[k])
    if x != x:
        return 0
    x = int(x) if x not in (math.inf, -math.inf) else (n if x > 0 else -n)
    if x < 0:
        x = max(0, n + x)
    return min(x, n)


def reduce_array(interp, arr, a):
    if not a or not isinstance(a[0], (Func, Native)):
        raise Unmodeled('js-array-callback')
    items = list(arr)
    if len(a) > 1:
        acc = a[1]
    elif items:
        acc = items.pop(0)
    else:
        raise JSThrow('Reduce of empty array with no initial value', 'TypeError')
    for i, v in enumerate(items):
        interp.tick()
        acc = interp.call(a[0], UNDEF, [acc, v, float(i), arr])
    return acc


def sort_array(interp, arr, a):
    import functools
    if a and isinstance(a[0], (Func, Native)):
        fn = a[0]

        def cmp(x, y):
            r = to_num(interp.call(fn, UNDEF, [x, y]))
            return -1 if r < 0 else (1 if r > 0 else 0)
        arr.sort(key=functools.cmp_to_key(cmp))
    else:
        arr.sort(key=lambda x: to_str(x))
    return arr


def splice_array(arr, a):
    start = arr_idx(a, 0, len(arr), 0)
    cnt = len(arr) - start if len(a) < 2 else max(0, int(to_num(a[1])))
    removed = arr[start:start + cnt]
    arr[start:start + cnt] = a[2:]
    return JArr(removed)


def object_static(interp, key):
    def keys(i, a):
        o = a[0]
        if isinstance(o, JObj):
            return JArr(list(o.keys()))
        if isinstance(o, JArr):
            return JArr([str(k) for k in range(len(o))])
        raise Unmodeled('js-object-keys')
    table = {
        'keys': keys,
        'values': lambda i, a: JArr(list(a[0].values())) if isinstance(a[0], JObj) else raise_(Unmodeled('js-object-values')),
        'entries': lambda i, a: JArr([JArr([k, v]) for k, v in a[0].items()]) if isinstance(a[0], JObj) else raise_(Unmodeled('js-object-entries')),
        'assign': lambda i, a: ([a[0].update(x) for x in a[1:] if isinstance(x, JObj)], a[0])[1] if a and isinstance(a[0], JObj) else raise_(Unmodeled('js-object-assign')),
        'freeze': lambda i, a: a[0],
        'fromEntries': lambda i, a: JObj({to_str(p[0]): p[1] for p in a[0]}) if isinstance(a[0], JArr) else raise_(Unmodeled('js-object-fromentries')),
    }
    if key not in table:
        raise Unmodeled('js-object-static')
    return BoundMethod(table[key])


def array_static(interp, key):
    if key == 'isArray':
        return BoundMethod(lambda i, a: isinstance(a[0], JArr) if a else False)
    if key == 'of':
        return BoundMethod(lambda i, a: JArr(a))
    if key == 'from':
        def frm(i, a):
            src = a[0]
            if isinstance(src, (JArr, str)):
                items = list(src)
            elif isinstance(src, JObj) and isinstance(src.get('length'), float):
                items = [src.get(str(k), UNDEF) for k in range(int(src['length']))]
            elif isinstance(src, HostStyle) and not src.computed and len(a) == 1:
                return HostStyleItems(src.name)
            else:
                raise Unmodeled('js-array-from')
            if len(a) > 1:
                items = [i.call(a[1], UNDEF, [v, float(k)]) for k, v in enumerate(items)]
            return JArr(items)
        return BoundMethod(frm)
    raise Unmodeled('js-array-static')


def number_static(interp, key):
    if key == 'isInteger':
        def is_int(i, a):
            if a and isinstance(a[0], Rt) and a[0].kind in ('n', 'T'):
                r = i.new_reg()
                i.emit('mfn', r, 'isInteger', operand(a[0]))
                return Rt(r, 'b')
            return isinstance(a[0], float) and a[0] == a[0] and a[0] not in (math.inf, -math.inf) and a[0] == int(a[0])
        return BoundMethod(is_int)
    if key == 'isNaN':
        return BoundMethod(lambda i, a: isinstance(a[0], float) and a[0] != a[0])
    if key == 'parseFloat':
        return BoundMethod(lambda i, a: interp.n_parseFloat(i, None, a))
    if key == 'parseInt':
        return BoundMethod(lambda i, a: interp.n_parseInt(i, None, a))
    if key == 'EPSILON':
        return 2.220446049250313e-16
    raise Unmodeled('js-number-static')


def string_static(interp, key):
    if key == 'fromCharCode':
        return BoundMethod(lambda i, a: ''.join(chr(int(to_num(x))) for x in a))
    raise Unmodeled('js-string-static')


MATH = {
    'floor': lambda x: math.floor(x) if x == x and x not in (math.inf, -math.inf) else x,
    'ceil': lambda x: math.ceil(x) if x == x and x not in (math.inf, -math.inf) else x,
    'round': lambda x: math.floor(x + 0.5) if x == x and x not in (math.inf, -math.inf) else x,
    'abs': abs,
    'trunc': lambda x: math.trunc(x) if x == x and x not in (math.inf, -math.inf) else x,
    'sqrt': lambda x: math.sqrt(x) if x >= 0 else math.nan,
    'sign': lambda x: (x > 0) - (x < 0) if x == x else math.nan,
}


# ---- the host objects ----------------------------------------------------------------------------------------------------------------

SPECIAL_ELEM_PROPS = {
    'body': 'body', 'documentElement': 'html', 'head': 'head',
}
ELEM_NAV = {'shadowRoot': 'shadowRoot', 'host': 'host', 'assignedSlot': 'assignedSlot', 'parentElement': 'parentElement', 'parentNode': 'parentNode', 'firstElementChild': 'firstElementChild', 'lastElementChild': 'lastElementChild',
            'nextElementSibling': 'nextElementSibling', 'previousElementSibling': 'previousElementSibling', 'firstChild': 'firstChild', 'lastChild': 'lastChild',
            'nextSibling': 'nextSibling', 'previousSibling': 'previousSibling'}
# the reads of a node that give a register: property -> kind of the value
NODE_READS = {'nodeType': 'n', 'nodeName': 's', 'tagName': 'any', 'localName': 'sn', 'namespaceURI': 'sn', 'nodeValue': 'sn', 'data': 'any', 'isConnected': 'b', 'childElementCount': 'n'}


def doc_get(interp, d, key, for_call):
    if key in SPECIAL_ELEM_PROPS:
        interp.need_dom()
        n = interp.new_node('e')
        interp.emit('elem', n, SPECIAL_ELEM_PROPS[key], '')
        return HostElem(n)
    if key == 'getAnimations':
        return BoundMethod(m_get_animations('doc'))
    if key == 'getElementById':
        def f(i, a):
            i.need_dom()
            if not a or not isinstance(a[0], str):
                raise Unmodeled('host-getElementById-argument')
            n = i.new_node('e')
            i.emit('elem', n, 'byid', a[0])
            return HostElem(n, True)
        return BoundMethod(f)
    if key in ('getElementsByTagName', 'getElementsByClassName'):
        return BoundMethod(lambda i, a: live_collection(i, 'doc', key, a))
    if key == 'querySelector':
        return BoundMethod(lambda i, a: query(i, 'doc', a))
    if key == 'querySelectorAll':
        return BoundMethod(lambda i, a: query_all(i, 'doc', a))
    if key == 'defaultView':
        return interp.glob.vars['window']
    if key == 'timeline':
        return HostTimeline('timeline')
    if key == 'styleSheets':
        interp.need_dom()
        return HostSheetList('doc')
    if key == 'adoptedStyleSheets':
        interp.need_dom()
        return HostSheetList('adopted')
    if key == 'createElement':
        def mk(i, a):
            i.need_dom()
            if not a:
                raise Unmodeled('host-createElement-argument')
            n = i.new_node('e')
            i.emit('create', n, to_str(a[0]), '')
            el = HostElem(n)
            el.tag = to_str(a[0])
            return el
        return BoundMethod(mk)
    if key == 'createElementNS':
        def mkns(i, a):
            i.need_dom()
            if len(a) < 2 or not isinstance(a[1], str) or ':' in a[1] or not (a[0] is None or isinstance(a[0], str)):
                raise Unmodeled('host-createElementNS-argument')
            n = i.new_node('e')
            i.emit('create', n, a[1], a[0] or '')
            return HostElem(n)
        return BoundMethod(mkns)
    if key in ('createTextNode', 'createComment'):
        def mkt(i, a):
            i.need_dom()
            if not a:
                raise Unmodeled('host-' + key + '-argument')
            n = i.new_node('e')
            i.emit('ctext' if key == 'createTextNode' else 'ccomment', n, to_str(a[0]))
            return HostElem(n)
        return BoundMethod(mkt)
    if key == 'createDocumentFragment':
        def mkf(i, a):
            i.need_dom()
            n = i.new_node('e')
            i.emit('cfrag', n)
            return HostElem(n)
        return BoundMethod(mkf)
    raise Unmodeled('dom-document-' + key)


def query(interp, root, a):
    interp.need_dom()
    if not a or not isinstance(a[0], str):
        raise Unmodeled('host-querySelector-argument')
    # `document.querySelector('#name')` for an id the markup does not have, when nothing the page has done could give an element that id (an attribute, innerHTML, a clone): there is no such element,
    # and a page that asks first (`if (template)`) is not a branch on a fact of the library
    if root == 'doc' and re.fullmatch(r'#[A-Za-z_][\w-]*', a[0]) and a[0][1:] not in interp.ids and not interp.ids_may_change():
        return None
    n = interp.new_node('e')
    interp.emit('elem', n, 'sel', root, a[0])
    # a `<template>` of the document by its id, when nothing the page has done could have moved it or given another element the id: it is there (a page that asks first, `if (template)`, takes the branch,
    # and `.content` is its fragment)
    if root == 'doc' and re.fullmatch(r'#[A-Za-z_][\w-]*', a[0]) and a[0][1:] in interp.template_ids and not interp.ids_may_change() and not interp.template_may_have_moved():
        el = HostElem(n)
        el.tag = 'template'
        return el
    return HostElem(n, True)


def live_collection(interp, root, key, a):
    """getElementsByTagName and getElementsByClassName: a live HTMLCollection, read again at each access (a selector that means the same for names the selector syntax can spell plainly)."""
    interp.need_dom()
    if not a or not isinstance(a[0], str):
        raise Unmodeled('host-' + key + '-argument')
    if key == 'getElementsByTagName':
        if a[0] != '*' and not re.fullmatch(r'[A-Za-z][A-Za-z0-9-]*', a[0]):
            raise Unmodeled('host-getElementsByTagName-name')
        if a[0] != a[0].lower():
            raise Unmodeled('host-getElementsByTagName-case')
        return HostList(root, a[0], 'qsa')
    classes = a[0].split()
    if not classes or any(not re.fullmatch(r'[A-Za-z_][A-Za-z0-9_-]*', c) for c in classes):
        raise Unmodeled('host-getElementsByClassName-name')
    return HostList(root, ''.join('.' + c for c in classes), 'qsa')


def query_all(interp, root, a):
    interp.need_dom()
    if not a or not isinstance(a[0], str):
        raise Unmodeled('host-querySelectorAll-argument')
    n = interp.new_node('l')
    interp.emit('qsa', n, root, a[0])
    return HostList(n, None, 'static', offline_matches(interp, root, a[0]))


# The selectors whose matches in the page's own markup the evaluator can list: an optional type and attribute-presence tests (`div[data-name]`, `[data-x][data-y]`). The count and the attributes are
# those of the markup the page was parsed from; they are used while the program has not changed the tree or an attribute (MUTATING_OPS), and a mismatch with the document the runner holds is seen
# by the page record (the browsers' list of the page's test names) and the replay (the browsers run the same indexes).
OFFLINE_SELECTOR = re.compile(r'([A-Za-z][A-Za-z0-9]*)?((?:\[[A-Za-z][A-Za-z0-9_-]*\])*)')


def offline_matches(interp, root, selector):
    """The attributes of the elements of the document that ``selector`` matches, in tree order, or None when the evaluator cannot know them (another root or selector, a script that has changed the tree)."""
    m = OFFLINE_SELECTOR.fullmatch(selector.strip())
    if root != 'doc' or m is None or not selector.strip() or interp.mutated or interp.stale:
        return None
    tag = m.group(1)
    names = re.findall(r'\[([A-Za-z][A-Za-z0-9_-]*)\]', m.group(2) or '')
    return [attrs for t, attrs in interp.doc_elements if (tag is None or t == tag.lower()) and all(n.lower() in attrs for n in names)]


def list_get(interp, lst, key, for_call):
    if re.fullmatch(r'\d+', key):
        n = interp.new_node('e')
        if lst.kind == 'static':
            interp.emit('elem', n, 'list', lst.root, key)
            if lst.known is not None and int(key) < len(lst.known):
                el = HostElem(n)
                el.attrs = lst.known[int(key)]
                return el
        elif lst.kind == 'qsa':
            interp.emit('elem', n, 'qsa', lst.root, lst.selector, key)
        else:
            interp.emit('child', n, lst.root, lst.kind, key)
        return HostElem(n, True)
    if key == 'length':
        r = interp.new_reg()
        if lst.kind == 'static':
            interp.emit('llen', r, lst.root)
            if lst.known is not None:
                return float(len(lst.known))
        elif lst.kind == 'qsa':
            interp.emit('qlen', r, lst.root, lst.selector)
        else:
            interp.emit('nchildren', r, lst.root, lst.kind)
        return Rt(r, 'n')
    if key == 'item':
        def f(i, a):
            if not a or not isinstance(a[0], float) or a[0] != int(a[0]) or a[0] < 0:
                raise Unmodeled('host-nodelist-item')
            return list_get(i, lst, str(int(a[0])), False)
        return BoundMethod(f)
    raise Unmodeled('dom-nodelist-' + key)


def window_get(interp, w, key, for_call):
    g = interp.glob.vars
    if key in ('document', 'getComputedStyle', 'window', 'self', 'parent', 'top'):
        if key in ('parent', 'top'):
            return w
        return g[key]
    if key in g:
        return g[key]
    if interp.in_helper and not key.startswith('on'):
        return UNDEF   # a helper tests whether the window has the function it is about to define (`if (!window.assert_times_equal)`)
    raise Unmodeled('host-window-' + key)


def window_set(interp, w, key, value):
    """`window.name = value`: a property of the global object is a global variable (a helper script defines its functions this way). The handlers (`onload`) are listeners and are not modeled."""
    if not interp.in_helper or key.startswith('on') or key in ('location', 'document', 'window', 'self', 'top', 'parent', 'name', 'status'):
        raise Unmodeled('host-window-assign')   # only a helper script fills the window; a page's own assignment may replace something the browser owns
    interp.glob.vars[key] = value


def test_get(interp, t, key, for_call):
    if key == 'add_cleanup':
        def f(i, a):
            if not a or not isinstance(a[0], Func):
                raise Unmodeled('harness-add-cleanup')
            i.cur.cleanups.append(a[0])
            return UNDEF
        return BoundMethod(f)
    if key == 'step':
        def st(i, a):
            if not a or not isinstance(a[0], Func):
                raise Unmodeled('harness-step')
            return i.call(a[0], t, a[1:])
        return BoundMethod(st)
    if key == 'step_func':
        def sf(i, a):
            if not a or not isinstance(a[0], Func):
                raise Unmodeled('harness-step_func')
            return StepFunc(a[0])
        return BoundMethod(sf)
    if key == 'unreached_func':
        def uf(i, a):
            msg = to_str(a[0]) if a and isinstance(a[0], str) else ''
            return StepFunc(None, 'assert_unreached: %sReached unreachable code' % (msg + ' ' if msg else ''))
        return BoundMethod(uf)
    if key == 'step_timeout':
        def stt(i, a):
            return i.n_setTimeout(i, UNDEF, a)
        return BoundMethod(stt)
    if key == 'name':
        return interp.cur.name
    raise Unmodeled('harness-test-' + key)


def math_get(interp, m, key, for_call):
    if key in MATH:
        def f(i, a):
            if a and isinstance(a[0], Rt) and a[0].kind in ('n', 'T'):
                r = i.new_reg()
                i.emit('mfn', r, key, operand(a[0]))   # `Math.round(x)` of a number only the library has: the runner computes it
                return Rt(r, 'n')
            return float(MATH[key](to_num(a[0]) if a else math.nan))
        return BoundMethod(f)
    if key in ('max', 'min'):
        def mm(i, a):
            xs = [to_num(x) for x in a]
            if not xs:
                return -math.inf if key == 'max' else math.inf
            if any(x != x for x in xs):
                return math.nan
            return max(xs) if key == 'max' else min(xs)
        return BoundMethod(mm)
    if key == 'PI':
        return math.pi
    if key == 'pow':
        return BoundMethod(lambda i, a: i.e_bin(('bin', '**', ('val', a[0]), ('val', a[1])), None))
    raise Unmodeled('js-math-' + key)


def node_argument(v):
    """The field of an op for an argument of append() and its kin: a node, or the string a text node is made from."""
    if isinstance(v, HostElem):
        return 'e:' + v.name
    if isinstance(v, Rt):
        raise Unmodeled('computed-value-expression')
    if isinstance(v, (str, float, bool)) or v is None or v is UNDEF:
        return 's:' + to_str(v)
    raise Unmodeled('host-node-argument')


def need_node(v, what):
    if not isinstance(v, HostElem):
        raise Unmodeled('host-' + what + '-argument')
    return v


def dom_method(op, nargs=None, variadic=False, returns=None):
    """A method of a node that is one op of the program. ``returns``: 'arg0' (the argument is returned), 'arg1', None (undefined)."""
    def maker(el):
        def call(i, a):
            if variadic:
                fields = [node_argument(x) for x in a]
            else:
                if len(a) < nargs:
                    raise Unmodeled('host-' + op + '-argument')
                fields = [need_node(x, op).name for x in a[:nargs]]
            i.emit(op, el.name, *fields)
            if returns == 'arg0':
                return a[0]
            if returns == 'arg1':
                return a[1]
            return UNDEF
        return call
    return maker


def m_insert_before(el):
    def call(i, a):
        if len(a) < 2:
            raise Unmodeled('host-insertBefore-argument')
        child = need_node(a[0], 'insertBefore')
        if a[1] is None:
            ref = 'N:'
        else:
            ref = 'e:' + need_node(a[1], 'insertBefore').name
        i.emit('insertbefore', el.name, child.name, ref)
        return child
    return call


def m_clone(el):
    def call(i, a):
        deep = bool(truthy(a[0])) if a else False
        n = i.new_node('e')
        i.emit('clone', n, el.name, 'true' if deep else 'false')
        return HostElem(n)
    return call


def m_has_children(el):
    def call(i, a):
        r = i.new_reg()
        i.emit('nread', r, el.name, 'hasChildNodes')
        return Rt(r, 'b')
    return call


def m_contains(el):
    def call(i, a):
        r = i.new_reg()
        if not a or not (a[0] is None or isinstance(a[0], HostElem)):
            raise Unmodeled('host-contains-argument')
        i.emit('contains', r, el.name, operand(a[0]))
        return Rt(r, 'b')
    return call


def m_matches(el):
    def call(i, a):
        if not a or not isinstance(a[0], str):
            raise Unmodeled('host-matches-argument')
        r = i.new_reg()
        i.emit('matches', r, el.name, a[0])
        return Rt(r, 'b')
    return call


def m_closest(el):
    def call(i, a):
        if not a or not isinstance(a[0], str):
            raise Unmodeled('host-closest-argument')
        n = i.new_node('e')
        i.emit('closest', n, el.name, a[0])
        return HostElem(n, True)
    return call


DOM_METHODS = {
    'appendChild': dom_method('appendchild', 1, returns='arg0'),
    'removeChild': dom_method('removechild', 1, returns='arg0'),
    'replaceChild': dom_method('replacechild', 2, returns='arg1'),
    'insertBefore': m_insert_before,
    'append': dom_method('append', variadic=True),
    'prepend': dom_method('prepend', variadic=True),
    'replaceChildren': dom_method('replacechildren', variadic=True),
    'before': dom_method('before', variadic=True),
    'after': dom_method('after', variadic=True),
    'replaceWith': dom_method('replacewith', variadic=True),
    'remove': dom_method('remove', 0),
    'cloneNode': m_clone,
    'hasChildNodes': m_has_children,
    'contains': m_contains,
    'matches': m_matches,
    'closest': m_closest,
}


def m_attach_shadow(el):
    def call(i, a):
        i.need_dom()
        if not a or not isinstance(a[0], JObj):
            raise Unmodeled('host-attachShadow-argument')
        init = a[0]
        mode = init.get('mode', UNDEF)
        if not isinstance(mode, str) or any(k not in ('mode', 'delegatesFocus', 'clonable', 'serializable') for k in init):
            raise Unmodeled('host-attachShadow-argument')   # slotAssignment and customElementRegistry are not modeled
        if any(init.get(k, False) not in (False, UNDEF) for k in ('clonable', 'serializable')):
            raise Unmodeled('host-attachShadow-argument')   # they change cloneNode() and getHTML(), which the program does not carry
        n = i.new_node('e')
        i.emit('attach', n, el.name, mode)
        return HostElem(n, False, True)
    return call


def m_get_element_by_id(el):
    def call(i, a):
        i.need_dom()
        if not a or not isinstance(a[0], str):
            raise Unmodeled('host-getElementById-argument')
        n = i.new_node('e')
        i.emit('elem', n, 'byidin', el.name, a[0])
        return HostElem(n, True)
    return call


def m_set_html_unsafe(el):
    def call(i, a):
        i.need_dom()
        if not a or isinstance(a[0], (Rt, Host)):
            raise Unmodeled('host-setHTMLUnsafe-argument')
        i.emit('ihsetu', el.name, to_str(a[0]))
        return UNDEF
    return call


# The names a page may give an element as properties of its own: the interpolation harness's (`interpolate`, `measure` on the elements it makes, and `target` on its container). An element has no such
# property of its own: `target` is one of an `<a>`, `<area>`, `<base>`, `<form>` and `<link>`, so a tag the evaluator does not know the element has is refused. The evaluator holds them on its own object for the
# element: no op, since no op could read them.
EXPANDO = ('interpolate', 'measure', 'target')
NOT_TARGET = ('a', 'area', 'base', 'form', 'link')


def elem_get(interp, el, key, for_call):
    typed = elem_typed_get(interp, el, key, for_call)
    if typed is not None:
        return typed
    if key in el.props:
        return el.props[key]
    if key in ('getElementById', 'styleSheets', 'adoptedStyleSheets', 'host') and not el.root:
        raise Unmodeled('dom-element-' + key)   # members of a shadow root: on an element they are undefined (or another thing), and the evaluator does not know which
    if key == 'getElementById':
        return BoundMethod(m_get_element_by_id(el))
    if key == 'content' and el.tag == 'template':
        n = interp.new_node('e')
        interp.emit('elem', n, 'nav', el.name, 'templateContent')   # the DocumentFragment a template keeps what is inside it in
        return HostElem(n)
    if key == 'getAnimations' and not el.root:
        return BoundMethod(m_get_animations(el.name))
    if key == 'animate' and not el.root:
        return BoundMethod(m_animate(el))
    if key == 'setHTMLUnsafe':
        return BoundMethod(m_set_html_unsafe(el))
    if key == 'addEventListener':
        return BoundMethod(lambda i, a: i.add_event_listener(el, a))
    if key == 'removeEventListener':
        def remove(i, a):
            # a listener that counts or collects stops (``lrm``); the others are not modeled
            cell = i.cell_listeners.pop(id(a[1].fn if isinstance(a[1], StepFunc) else a[1]), None) if len(a) > 1 else None
            if cell is None:
                raise Unmodeled('host-removeEventListener')
            i.emit('hrm' if cell in i.block_ids else 'lrm', cell)
            return UNDEF
        return BoundMethod(remove)
    if key == 'attachShadow':
        return BoundMethod(m_attach_shadow(el))
    if key == 'styleSheets':
        interp.need_dom()
        return HostSheetList('doc', el.name)
    if key == 'adoptedStyleSheets':
        interp.need_dom()
        return HostSheetList('adopted', el.name)
    if key == 'sheet':
        n = interp.new_node('o')
        interp.emit('sheetof', n, el.name)
        return HostObj(n, 'sheet')
    if key in ELEM_NAV:
        n = interp.new_node('e')
        interp.emit('elem', n, 'nav', el.name, ELEM_NAV[key])
        return HostElem(n, True, key == 'shadowRoot')
    if key in NODE_READS:
        r = interp.new_reg()
        interp.emit('nread', r, el.name, key)
        return Rt(r, NODE_READS[key])
    if key == 'textContent':
        known = interp.script_text(el)
        if known is not None:
            return known
        r = interp.new_reg()
        interp.emit('tcget', r, el.name)
        return Rt(r, 'sn')
    if key in ('innerHTML', 'outerHTML'):
        r = interp.new_reg()
        interp.emit('ihget' if key == 'innerHTML' else 'ohget', r, el.name)
        return Rt(r, 's')
    if key in ('children', 'childNodes'):
        return HostList(el.name, None, 'elements' if key == 'children' else 'nodes')
    if key == 'ownerDocument':
        return interp.glob.vars['document']
    if key in DOM_METHODS:
        return BoundMethod(DOM_METHODS[key](el))
    if key == 'style':
        s = interp.new_node('s')
        interp.emit('style', s, el.name)
        return HostStyle(s, False)
    if key == 'classList':
        return HostClassList(el.name)
    if key == 'getAttribute':
        def f(i, a):
            r = i.new_reg()
            if not a or not isinstance(a[0], str):
                raise Unmodeled('host-getAttribute-argument')
            if el.attrs is not None and not i.mutated:
                # an element of a list made from the markup: its attributes are what the markup says (a name with no value reads as the empty string, an absent one as null)
                if a[0].lower() not in el.attrs:
                    return None
                return el.attrs[a[0].lower()] or ''
            i.emit('getattr', r, el.name, a[0])
            return Rt(r, 'sn')
        return BoundMethod(f)
    if key == 'hasAttribute':
        def f(i, a):
            r = i.new_reg()
            if not a or not isinstance(a[0], str):
                raise Unmodeled('host-hasAttribute-argument')
            i.emit('hasattr', r, el.name, a[0])
            return Rt(r, 'b')
        return BoundMethod(f)
    if key == 'setAttribute':
        def f(i, a):
            if len(a) < 2 or not isinstance(a[0], str):
                raise Unmodeled('host-setAttribute-argument')
            i.emit('setattr', el.name, a[0], to_str(a[1]))
            return UNDEF
        return BoundMethod(f)
    if key == 'removeAttribute':
        def f(i, a):
            if not a or not isinstance(a[0], str):
                raise Unmodeled('host-removeAttribute-argument')
            i.emit('rmattr', el.name, a[0])
            return UNDEF
        return BoundMethod(f)
    if key in ('getElementsByTagName', 'getElementsByClassName'):
        return BoundMethod(lambda i, a: live_collection(i, el.name, key, a))
    if key == 'querySelector':
        return BoundMethod(lambda i, a: query(i, el.name, a))
    if key == 'querySelectorAll':
        return BoundMethod(lambda i, a: query_all(i, el.name, a))
    if key in ('id', 'className'):
        r = interp.new_reg()
        interp.emit('getattr', r, el.name, 'id' if key == 'id' else 'class')
        return Rt(r, 'sn')
    raise Unmodeled('dom-element-' + key)


def css_get(interp, c, key, for_call):
    if key == 'supports':
        def f(i, a):
            if not a:
                raise Unmodeled('host-CSS-supports-argument')   # a TypeError of the page
            r = i.new_reg()
            if any(isinstance(x, Rt) and x.kind in ('s', 'any') for x in a[:2]):
                # a condition made of a string the library gave: the runner reads the registers (``csssupportsv``)
                i.emit('csssupportsv', r, *[operand(x if isinstance(x, Rt) else to_str(x)) for x in a[:2]])
                return Rt(r, 'b')
            args = [to_str(x) for x in a[:2]]
            i.emit('csssupports', r, *args)
            return Rt(r, 'b')
        return BoundMethod(f)
    if key == 'escape':
        def f(i, a):
            if not a:
                raise Unmodeled('host-CSS-escape-argument')
            r = i.new_reg()
            i.emit('cssescape', r, to_str(a[0]))
            return Rt(r, 's')
        return BoundMethod(f)
    if key in TYPED_UNIT_FACTORIES:
        def f(i, a, key=key):
            r = i.new_reg()
            i.emit('yst', r, 'CSS', key, *[typed_arg(i, x) for x in a])
            return Rt(r, 'T', made=True, cls='CSSUnitValue', known={'value': a[0], 'unit': key.lower()} if len(a) == 1 and isinstance(a[0], float) else None)
        return BoundMethod(f)
    raise Unmodeled('host-CSS-' + key)


def elem_set(interp, el, key, value):
    if key == 'style':
        # [PutForwards=cssText]: the assignment is el.style.cssText = value
        s = interp.new_node('s')
        interp.emit('style', s, el.name)
        interp.emit('scsstext', s, null_empty(value))
        return
    if key in ('id', 'className'):
        interp.emit('setattr', el.name, 'id' if key == 'id' else 'class', to_str(value))
        return
    if key == 'slot':
        interp.emit('setattr', el.name, 'slot', to_str(value))
        return
    if key in ('textContent', 'innerHTML'):
        # [LegacyNullToEmptyString] for both: null is the empty string
        if key == 'textContent' and isinstance(value, Rt) and value.kind in ('s', 'sn', 'any'):
            interp.emit('tcsetv', el.name, operand(value))   # a string the library gave, written back (a clean-up that restores the text it read)
            return
        interp.emit('tcset' if key == 'textContent' else 'ihset', el.name, null_empty(value))
        return
    if key == 'data':
        interp.emit('dset', el.name, to_str(value))
        return
    if key == 'adoptedStyleSheets':
        if not isinstance(value, JArr) or any(not (isinstance(x, HostObj) and x.kind == 'sheet') for x in value):
            raise Unmodeled('host-adoptedStyleSheets-assign')
        interp.emit('radoptset', el.name, *[x.name for x in value])
        return
    if key in EXPANDO and not el.root and (key != 'target' or (el.tag is not None and el.tag.lower() not in NOT_TARGET)):
        el.props[key] = value
        return
    raise Unmodeled('dom-element-assign-' + key)


def classlist_get(interp, cl, key, for_call):
    if key in ('add', 'remove'):
        def f(i, a):
            if not a or any(not isinstance(x, str) for x in a):
                raise Unmodeled('host-classList-argument')
            i.emit('class' + key, cl.name, *a)
            return UNDEF
        return BoundMethod(f)
    if key == 'toggle':
        def t(i, a):
            if len(a) != 1 or not isinstance(a[0], str):
                raise Unmodeled('host-classList-argument')
            r = i.new_reg()
            i.emit('classtoggle', r, cl.name, a[0])
            return Rt(r, 'b')
        return BoundMethod(t)
    if key == 'contains':
        def c(i, a):
            r = i.new_reg()
            i.emit('classhas', r, cl.name, a[0] if a and isinstance(a[0], str) else raise_(Unmodeled('host-classList-argument')))
            return Rt(r, 'b')
        return BoundMethod(c)
    raise Unmodeled('dom-classList-' + key)


def style_get(interp, st, key, for_call):
    prefix = 'c' if st.computed else ''
    if key == 'getPropertyValue':
        def f(i, a):
            if not a or not isinstance(a[0], str):
                raise Unmodeled('host-getPropertyValue-argument')
            r = i.new_reg()
            i.track_sizes(st, a[0])
            i.emit('sget', r, st.name, a[0])
            return Rt(r, 's')
        return BoundMethod(f)
    if key == 'getPropertyPriority':
        def f(i, a):
            if not a or not isinstance(a[0], str):
                raise Unmodeled('host-getPropertyPriority-argument')
            r = i.new_reg()
            i.emit('sprio', r, st.name, a[0])
            return Rt(r, 's')
        return BoundMethod(f)
    if key == 'setProperty':
        def f(i, a):
            if len(a) < 2 or not isinstance(a[0], str):
                raise Unmodeled('host-setProperty-argument')
            if to_str(a[0]) == 'margin-trim' and not st.computed:
                raise Unmodeled('host-style-margin-trim')
            if isinstance(a[1], Rt):
                if a[1].kind not in ('s', 'sn', 'n', 'b'):
                    raise Unmodeled('computed-value-expression')
                # a value that is a register (a string the page made of a number the library gave, or a string of the library's): the runner reads it (``ssetv``)
                i.emit('ssetv', st.name, a[0], operand(a[1]), null_empty(a[2]) if len(a) > 2 and a[2] is not UNDEF else '')
                return UNDEF
            i.emit('sset', st.name, a[0], null_empty(a[1]), null_empty(a[2]) if len(a) > 2 and a[2] is not UNDEF else '')
            return UNDEF
        return BoundMethod(f)
    if key == 'removeProperty':
        def f(i, a):
            if not a or not isinstance(a[0], str):
                raise Unmodeled('host-removeProperty-argument')
            r = i.new_reg()
            i.emit('sremove', r, st.name, a[0])
            return Rt(r, 's')
        return BoundMethod(f)
    if key == 'item':
        def f(i, a):
            if a and isinstance(a[0], Rt) and a[0].kind == 'n':
                r = i.new_reg()
                i.emit('sitem', r, st.name, 'r:' + a[0].reg)
                return Rt(r, 's')
            if not a or not isinstance(a[0], float):
                raise Unmodeled('host-item-argument')
            r = i.new_reg()
            i.emit('sitem', r, st.name, js_num_str(a[0]))
            return Rt(r, 's')
        return BoundMethod(f)
    if key == 'length':
        r = interp.new_reg()
        interp.emit('slen', r, st.name)
        return Rt(r, 'n')
    if key == 'cssText':
        r = interp.new_reg()
        interp.emit('scss', r, st.name)
        return Rt(r, 's')
    if key in ('parentRule',):
        raise Unmodeled('cssom-parentRule')
    if re.fullmatch(r'\d+', key):
        raise Unmodeled('host-style-index')
    if for_call and key not in ('getPropertyValue',):
        raise Unmodeled('host-style-method-' + key)
    interp.track_sizes(st, key)
    r = interp.new_reg()
    interp.emit('sattr', r, st.name, key)
    return Rt(r, 'any')


def null_empty(v):
    """[LegacyNullToEmptyString] CSSOMString: null is the empty string, everything else is converted as any string."""
    return '' if v is None else to_str(v)


def style_set(interp, st, key, value):
    if st.computed:
        # the computed declaration is read-only: the assignment is an error in strict mode, and a no-op otherwise; the runner decides by the library
        pass
    if key == 'cssText':
        if isinstance(value, Rt):
            interp.emit('scsstextv', st.name, operand(value))
            return
        interp.emit('scsstext', st.name, null_empty(value))
        return
    if key in ('marginTrim', 'margin-trim') and not st.computed:
        # margin-trim changes the used margins of the children, which a getComputedStyle() of a margin reads back (the resolved value of a margin is its used value) and which no layout here
        # has: the page and the replay of its program (the same page, with the program in the place of its scripts) answer differently in the browsers
        raise Unmodeled('host-style-margin-trim')
    if isinstance(value, Rt):
        # a string the library gave, which the page writes back (`div.style[property] = readValue`): the runner reads the register
        interp.emit('sattrsetv', st.name, key, operand(value))
        return
    interp.emit('sattrset', st.name, key, null_empty(value))


# The legacy names of the codes of DOMException, which `assert_throws_dom` accepts for the name of the exception that has the code (testharness.js, `assert_throws_dom`: its table of code names).
LEGACY_DOM_ERRORS = {
    'INDEX_SIZE_ERR': 'IndexSizeError', 'HIERARCHY_REQUEST_ERR': 'HierarchyRequestError', 'WRONG_DOCUMENT_ERR': 'WrongDocumentError', 'INVALID_CHARACTER_ERR': 'InvalidCharacterError',
    'NO_MODIFICATION_ALLOWED_ERR': 'NoModificationAllowedError', 'NOT_FOUND_ERR': 'NotFoundError', 'NOT_SUPPORTED_ERR': 'NotSupportedError', 'INUSE_ATTRIBUTE_ERR': 'InUseAttributeError',
    'INVALID_STATE_ERR': 'InvalidStateError', 'SYNTAX_ERR': 'SyntaxError', 'INVALID_MODIFICATION_ERR': 'InvalidModificationError', 'NAMESPACE_ERR': 'NamespaceError',
    'INVALID_ACCESS_ERR': 'InvalidAccessError', 'TYPE_MISMATCH_ERR': 'TypeMismatchError', 'SECURITY_ERR': 'SecurityError', 'NETWORK_ERR': 'NetworkError', 'ABORT_ERR': 'AbortError',
    'URL_MISMATCH_ERR': 'URLMismatchError', 'QUOTA_EXCEEDED_ERR': 'QuotaExceededError', 'TIMEOUT_ERR': 'TimeoutError', 'INVALID_NODE_TYPE_ERR': 'InvalidNodeTypeError', 'DATA_CLONE_ERR': 'DataCloneError',
}
# The interfaces of Typed OM (css-typed-om-1), and of DOMMatrix, which its transform components read and give: an object of one of them is a register of kind `T` (the runner holds it, the Y ops make and
# read it: tools/conformance/css_cssom_script_suite.c "Typed OM"), and the evaluator knows its members only as the ops that ask the library.
TYPED_CLASSES = {'CSSStyleValue', 'CSSKeywordValue', 'CSSNumericValue', 'CSSUnitValue', 'CSSMathValue', 'CSSMathSum', 'CSSMathProduct', 'CSSMathNegate', 'CSSMathInvert', 'CSSMathMin', 'CSSMathMax',
                 'CSSMathClamp', 'CSSUnparsedValue', 'CSSVariableReferenceValue', 'CSSImageValue', 'CSSTransformValue', 'CSSTransformComponent', 'CSSTranslate', 'CSSRotate', 'CSSScale', 'CSSSkew',
                 'CSSSkewX', 'CSSSkewY', 'CSSPerspective', 'CSSMatrixComponent', 'CSSColorValue', 'CSSRGB', 'CSSHSL', 'CSSHWB', 'CSSLab', 'CSSLCH', 'CSSOKLab', 'CSSOKLCH', 'CSSColor',
                 'DOMMatrix', 'DOMMatrixReadOnly', 'StylePropertyMap', 'StylePropertyMapReadOnly'}
TYPED_UNIT_FACTORIES = {'number', 'percent', 'em', 'ex', 'cap', 'ch', 'ic', 'lh', 'rem', 'rex', 'rcap', 'rch', 'ric', 'rlh', 'vw', 'vh', 'vi', 'vb', 'vmin', 'vmax', 'svw', 'svh', 'svi', 'svb', 'svmin', 'svmax',
                        'lvw', 'lvh', 'lvi', 'lvb', 'lvmin', 'lvmax', 'dvw', 'dvh', 'dvi', 'dvb', 'dvmin', 'dvmax', 'cqw', 'cqh', 'cqi', 'cqb', 'cqmin', 'cqmax', 'cm', 'mm', 'Q', 'in', 'pt', 'pc', 'px', 'deg',
                        'grad', 'rad', 'turn', 's', 'ms', 'Hz', 'kHz', 'dpi', 'dpcm', 'dppx', 'fr'}
# what a member of a typed object is, where the evaluator can say (the rest are `T`: a value of the library or a primitive, whichever the object has)
TYPED_STRING_METHODS = {'toString'}
JS_ERRORS = ('TypeError', 'RangeError', 'SyntaxError', 'ReferenceError', 'EvalError', 'URIError')
CTOR_NAMES = {'KeyframeEffect', 'Animation', 'TypeError', 'RangeError', 'SyntaxError', 'ReferenceError', 'EvalError', 'URIError', 'CSSRule', 'CSSStyleRule', 'CSSMediaRule', 'CSSImportRule', 'CSSNamespaceRule', 'CSSFontFaceRule', 'CSSPageRule', 'CSSKeyframesRule', 'CSSKeyframeRule', 'CSSSupportsRule',
              'CSSLayerBlockRule', 'CSSLayerStatementRule', 'CSSContainerRule', 'CSSScopeRule', 'CSSPropertyRule', 'CSSCounterStyleRule', 'CSSFontFeatureValuesRule', 'CSSStartingStyleRule',
              'CSSPositionTryRule', 'CSSNestedDeclarations', 'CSSFunctionRule', 'CSSFunctionDeclarations', 'CSSFunctionDescriptors', 'CSSStyleSheet', 'StyleSheet', 'MediaList'}


def index_field(v, what, runtime=False):
    """The field of an op for an index argument (an unsigned long); with ``runtime`` a number the runner gave (`sheet.cssRules.length`) is the register that holds it."""
    if v is UNDEF:
        return 'u:'
    if runtime and isinstance(v, Rt) and v.kind == 'n':
        return 'r:' + v.reg
    if isinstance(v, float) and v == int(v) and 0 <= v < 4294967296:
        return 'n:' + str(int(v))
    raise Unmodeled('host-' + what + '-index')


def text_arg(a, i, what):
    if len(a) <= i:
        raise Unmodeled('host-' + what + '-argument')
    return to_str(a[i])


def lookup_obj(interp, op, owner, kind, *fields, nullable=True):
    n = interp.new_node('o')
    interp.emit(op, n, *fields)
    return HostObj(n, kind, nullable)


def sheetlist_get(interp, lst, key, for_call):
    rt = (lst.root,) if lst.root else ()
    if lst.kind == 'doc':
        if key == 'length':
            r = interp.new_reg()
            interp.emit('rnsheets' if rt else 'nsheets', r, *rt)
            return Rt(r, 'n')
        if key == 'item' or re.fullmatch(r'\d+', key):
            def at(i, a, mode):
                n = i.new_node('o')
                i.emit('rsheetat' if rt else 'sheetat', n, *rt, str(int(a[0])), mode)
                return HostObj(n, 'sheet')
            if key == 'item':
                def item(i, a):
                    if not a or not isinstance(a[0], float) or a[0] != int(a[0]) or a[0] < 0:
                        raise Unmodeled('host-styleSheets-item')
                    return at(i, a, 'null')
                return BoundMethod(item)
            return at(interp, [float(key)], 'undefined')
        raise Unmodeled('dom-styleSheets-' + key)
    if key == 'length':
        r = interp.new_reg()
        interp.emit('radoptn' if rt else 'adoptn', r, *rt)
        return Rt(r, 'n')
    if re.fullmatch(r'\d+', key):
        n = interp.new_node('o')
        interp.emit('radoptat' if rt else 'adoptat', n, *rt, key)
        return HostObj(n, 'sheet')
    if key == 'push':
        def push(i, a):
            if len(a) != 1 or not isinstance(a[0], HostObj) or a[0].kind != 'sheet':
                raise Unmodeled('host-adoptedStyleSheets-push')
            i.emit('radoptpush' if rt else 'adoptpush', *rt, a[0].name)
            r = i.new_reg()
            i.emit('radoptn' if rt else 'adoptn', r, *rt)
            return Rt(r, 'n')
        return BoundMethod(push)
    raise Unmodeled('dom-adoptedStyleSheets-' + key)


def rulelist_get(interp, lst, key, for_call):
    if key == 'length':
        r = interp.new_reg()
        interp.emit('rlen', r, lst.owner)
        return Rt(r, 'n')
    if key == 'item' or re.fullmatch(r'\d+', key):
        def at(i, idx, mode):
            n = i.new_node('o')
            i.emit('ruleat', n, lst.owner, str(idx), mode)
            return HostObj(n, 'rule')
        if key == 'item':
            def item(i, a):
                if not a or not isinstance(a[0], float) or a[0] != int(a[0]) or a[0] < 0:
                    raise Unmodeled('host-cssRules-item')
                return at(i, int(a[0]), 'null')
            return BoundMethod(item)
        return at(interp, int(key), 'undefined')
    raise Unmodeled('dom-cssRules-' + key)


RULE_WRITABLE = {'selectorText', 'keyText', 'cssText', 'name', 'system', 'symbols', 'additiveSymbols', 'negative', 'prefix', 'suffix', 'range', 'pad', 'speakAs', 'fallback', 'fontFamily'}
RULE_NON_ATTRS = {'cssRules', 'style', 'media', 'parentRule', 'parentStyleSheet', 'type', 'insertRule', 'deleteRule', 'appendRule', 'findRule'}
# the constants of the CSSRule interface (CSSOM and the specifications that add to it): every rule object has them, whatever its type
RULE_CONSTANTS = {'STYLE_RULE': 1.0, 'CHARSET_RULE': 2.0, 'IMPORT_RULE': 3.0, 'MEDIA_RULE': 4.0, 'FONT_FACE_RULE': 5.0, 'PAGE_RULE': 6.0, 'KEYFRAMES_RULE': 7.0, 'KEYFRAME_RULE': 8.0,
                  'MARGIN_RULE': 9.0, 'NAMESPACE_RULE': 10.0, 'COUNTER_STYLE_RULE': 11.0, 'SUPPORTS_RULE': 12.0, 'FONT_FEATURE_VALUES_RULE': 14.0}


FEATURE_MAPS = ('annotation', 'ornaments', 'stylistic', 'swash', 'characterVariant', 'styleset', 'historicalForms')


def name_arg(a, what):
    """The name argument of a map method, as an operand."""
    if not a:
        raise Unmodeled('dom-FeatureValuesMap-%s-argument' % what)
    return operand(a[0]) if isinstance(a[0], Rt) else 's:' + to_str(a[0])


def fmap_values(interp, v):
    """The values a page gives `map.set()`: one number or an array of them, as operands."""
    values = list(v) if isinstance(v, JArr) else [v]
    if not all(isinstance(x, float) or (isinstance(x, Rt) and x.kind == 'n') for x in values):
        raise Unmodeled('dom-FeatureValuesMap-set-argument')
    return [operand(x) for x in values]


def fmap_read(interp, op, fm, *fields):
    r = interp.new_reg()
    interp.emit(op, r, fm.owner, fm.which, *fields)
    return r


def fmap_size(interp, fm):
    return Rt(fmap_read(interp, 'fmsize', fm), 'n')


def fmap_entry(interp, fm, index):
    """The pair `[name, values]` at an index of the map."""
    return JArr([Rt(fmap_read(interp, 'fmkey', fm, str(index)), 's'), Rt(fmap_read(interp, 'fmat', fm, str(index)), 'T', known={'numbers': True})])


def fmap_entries(interp, fm):
    """Every entry, for an iteration the page runs to its end: how many there are is the page's control flow (reveal)."""
    return JArr([fmap_entry(interp, fm, i) for i in range(int(interp.reveal(fmap_size(interp, fm))))])


class HostFmapIterator(Host):
    """`map.entries()`: the iterator of a feature value map, stepped with `next()` or run to its end by a spread or a `for ... of`."""

    def __init__(self, fm):
        Host.__init__(self, 'entries')
        self.fm = fm
        self.step = None


def fmap_iterator_get(interp, it, key, for_call):
    if key != 'next' or not for_call:
        raise Unmodeled('dom-FeatureValuesMap-iterator-' + key)
    if it.step is None:
        it.step = fmap_stepper(it.fm)
    return BoundMethod(lambda i, a: it.step(i))


def fmap_stepper(fm):
    """`map.entries()` that the page steps itself (`next()`): as an ECMAScript map iterator, an entry the page deleted after it was given does not move the ones that follow."""
    state = {'at': 0, 'given': []}

    def step(i):
        size = int(i.reveal(fmap_size(i, fm)))
        if state['at'] >= size:
            return JObj(value=UNDEF, done=True)
        pair = fmap_entry(i, fm, state['at'])
        state['at'] += 1
        state['given'].append(pair[0])
        return JObj(value=pair, done=False)

    def deleted(name):
        if any(name is k for k in state['given']):
            state['at'] -= 1
    fm.iterators.append(deleted)
    return step


def fmap_get(interp, fm, key, for_call):
    if key == 'size' and not for_call:
        return fmap_size(interp, fm)
    if for_call and key == 'get':
        return BoundMethod(lambda i, a: Rt(fmap_read(i, 'fmget', fm, name_arg(a, 'get')), 'T', known={'numbers': True}))
    if for_call and key == 'has':
        return BoundMethod(lambda i, a: Rt(fmap_read(i, 'fmhas', fm, name_arg(a, 'has')), 'b'))
    if for_call and key == 'set':
        def put(i, a):
            if len(a) != 2:
                raise Unmodeled('dom-FeatureValuesMap-set-argument')
            values = fmap_values(i, a[1])
            i.emit('fmset', fm.owner, fm.which, name_arg(a, key), *values)
            return UNDEF
        return BoundMethod(put)
    if for_call and key == 'delete':
        def drop(i, a):
            if not a:
                raise Unmodeled('dom-FeatureValuesMap-delete-argument')
            r = i.new_reg()
            i.emit('fmdelete', r, fm.owner, fm.which, name_arg(a, key))
            for tell in fm.iterators:
                tell(a[0])
            return Rt(r, 'b')
        return BoundMethod(drop)
    if for_call and key == 'clear':
        return BoundMethod(lambda i, a: (i.emit('fmclear', fm.owner, fm.which), UNDEF)[1])
    if for_call and key == 'keys':
        return BoundMethod(lambda i, a: JArr([pair[0] for pair in fmap_entries(i, fm)]))
    if for_call and key == 'values':
        return BoundMethod(lambda i, a: JArr([pair[1] for pair in fmap_entries(i, fm)]))
    if for_call and key == 'entries':
        return BoundMethod(lambda i, a: HostFmapIterator(fm))
    if for_call and key == 'forEach':
        def each(i, a):
            for name, values in fmap_entries(i, fm):
                i.call(a[0], UNDEF, [values, name, fm])
            return UNDEF
        return BoundMethod(each)
    raise Unmodeled('dom-FeatureValuesMap-' + key)


def obj_get(interp, ob, key, for_call):
    if key == 'constructor' and not for_call and ob.kind in ('sheet', 'rule', 'media'):
        r = interp.new_reg()
        interp.emit('rclass', r, ob.name)
        return JObj(name=Rt(r, 's'))
    if ob.kind == 'rule' and key in FEATURE_MAPS and not for_call:
        return HostFmap(ob.name, key)
    if ob.kind == 'mql':
        if key in ('media', 'matches'):
            r = interp.new_reg()
            interp.emit('mqread', r, ob.name, key)
            return Rt(r, 's' if key == 'media' else 'b')
        raise Unmodeled('dom-MediaQueryList-' + key)
    if ob.kind == 'media':
        if key == 'mediaText':
            r = interp.new_reg()
            interp.emit('mtext', r, ob.name)
            return Rt(r, 's')
        if key == 'length':
            r = interp.new_reg()
            interp.emit('mlen', r, ob.name)
            return Rt(r, 'n')
        if key == 'item' or re.fullmatch(r'\d+', key):
            def at(i, idx, mode):
                r = i.new_reg()
                i.emit('mitem', r, ob.name, str(idx), mode)
                return Rt(r, 'sn')
            if key == 'item':
                def item(i, a):
                    if not a or not isinstance(a[0], float) or a[0] != int(a[0]) or a[0] < 0:
                        raise Unmodeled('host-MediaList-item')
                    return at(i, int(a[0]), 'null')
                return BoundMethod(item)
            return at(interp, int(key), 'undefined')
        if key in ('appendMedium', 'deleteMedium'):
            def call(i, a):
                i.emit('mappend' if key == 'appendMedium' else 'mdelete', ob.name, text_arg(a, 0, key))
                return UNDEF
            return BoundMethod(call)
        raise Unmodeled('dom-MediaList-' + key)
    if key in ('cssRules', 'rules') and (ob.kind == 'sheet' or key == 'cssRules'):
        return HostRuleList(ob.name)
    if key == 'insertRule':
        def ins(i, a):
            r = i.new_reg()
            i.emit('insertrule', r, ob.name, text_arg(a, 0, 'insertRule'), index_field(a[1] if len(a) > 1 else UNDEF, 'insertRule', True))
            return Rt(r, 'n')
        return BoundMethod(ins)
    if key in ('deleteRule', 'removeRule'):
        def dele(i, a):
            if not a:
                raise Unmodeled('host-deleteRule-argument')
            if isinstance(a[0], str) and ob.kind == 'rule':
                arg = 's:' + a[0]
            else:
                arg = index_field(a[0], 'deleteRule')
            i.emit('deleterule' if key == 'deleteRule' else 'removerule', ob.name, arg)
            return UNDEF
        return BoundMethod(dele)
    if key == 'media':
        return lookup_obj(interp, 'omedia', None, 'media', ob.name)
    if ob.kind == 'sheet':
        if key == 'replaceSync':
            def rs(i, a):
                text = text_arg(a, 0, 'replaceSync')
                if '@navigation' in text:
                    # CSS Navigation is not among the pinned drafts (tools/css/DRAFTS_SHA256): what its rule is in the object model is not something the library can be held to
                    raise Unmodeled('unpinned-draft')
                i.emit('replacesync', ob.name, text)
                return UNDEF
            return BoundMethod(rs)
        if key == 'addRule':
            def add(i, a):
                r = i.new_reg()
                i.emit('addrule', r, ob.name, text_arg(a, 0, 'addRule'), text_arg(a, 1, 'addRule'), index_field(a[2] if len(a) > 2 else UNDEF, 'addRule'))
                return Rt(r, 'n')
            return BoundMethod(add)
        if key in ('href', 'title', 'type', 'disabled'):
            r = interp.new_reg()
            interp.emit('shattr', r, ob.name, key)
            return Rt(r, {'href': 'sn', 'title': 'sn', 'type': 's', 'disabled': 'b'}[key])
        if key == 'ownerNode':
            n = interp.new_node('e')
            interp.emit('ownernode', n, ob.name)
            return HostElem(n, True)
        if key == 'ownerRule':
            return lookup_obj(interp, 'ownerrule', None, 'rule', ob.name)
        raise Unmodeled('dom-sheet-' + key)
    if ob.kind == 'rule':
        if key == 'styleMap':
            s = interp.new_node('s')
            interp.emit('rstyle', s, ob.name)
            r = interp.new_reg()
            interp.emit('ymap', r, s, 'declared')
            return Rt(r, 'T')
        if key == 'style':
            s = interp.new_node('s')
            interp.emit('rstyle', s, ob.name)
            return HostStyle(s, False)
        if key == 'parentRule':
            return lookup_obj(interp, 'rparent', None, 'rule', ob.name)
        if key == 'parentStyleSheet':
            return lookup_obj(interp, 'rsheet', None, 'sheet', ob.name)
        if key == 'type':
            r = interp.new_reg()
            interp.emit('rtype', r, ob.name)
            return Rt(r, 'n')
        if key == 'appendRule':
            def app(i, a):
                i.emit('appendrule', ob.name, text_arg(a, 0, 'appendRule'))
                return UNDEF
            return BoundMethod(app)
        if key == 'findRule':
            def fnd(i, a):
                return lookup_obj(i, 'kfind', None, 'rule', ob.name, text_arg(a, 0, 'findRule'))
            return BoundMethod(fnd)
        if key == 'getParameters':
            return BoundMethod(lambda i, a: HostParams(ob.name))
        if for_call:
            raise Unmodeled('dom-rule-method-' + key)
        if key == 'length' or re.fullmatch(r'\d+', key):
            # the indexed getter and length of CSSKeyframesRule (and of nothing else): its keyframe rules
            if key == 'length':
                r = interp.new_reg()
                interp.emit('klen', r, ob.name)
                return Rt(r, 'any')
            n = interp.new_node('o')
            interp.emit('kat', n, ob.name, key)
            return HostObj(n, 'rule')
        if key in RULE_CONSTANTS:
            return RULE_CONSTANTS[key]
        r = interp.new_reg()
        interp.emit('rattr', r, ob.name, key)
        # (the attributes whose IDL type is a string are strings, with the string methods that other types share the names of, `slice` among them)
        return Rt(r, 's' if key in ('selectorText', 'cssText', 'keyText', 'conditionText', 'name', 'href', 'fontFamily') else 'any')
    raise Unmodeled('dom-object-' + key)


def obj_set(interp, ob, key, value):
    if ob.kind == 'media':
        if key == 'mediaText':
            interp.emit('mset', ob.name, null_empty(value))
            return
        raise Unmodeled('dom-MediaList-assign-' + key)
    if ob.kind == 'sheet':
        if key == 'disabled':
            interp.emit('sdisabled', ob.name, 'true' if truthy(value) else 'false')
            return
        raise Unmodeled('dom-sheet-assign-' + key)
    if ob.kind == 'rule':
        if key == 'media':
            # [PutForwards=mediaText]
            m = lookup_obj(interp, 'omedia', None, 'media', ob.name)
            interp.emit('mset', m.name, null_empty(value))
            return
        if key not in RULE_WRITABLE:
            raise Unmodeled('host-expando-assign')   # a property of the script's object for the rule, which the evaluator does not keep: the next test that reads it would not know
        interp.emit('rset', ob.name, key, null_empty(value) if key != 'cssText' else to_str(value))
        return
    raise Unmodeled('dom-object-assign-' + key)


def doc_set(interp, d, key, value):
    if key == 'adoptedStyleSheets':
        if not isinstance(value, JArr) or any(not (isinstance(x, HostObj) and x.kind == 'sheet') for x in value):
            raise Unmodeled('host-adoptedStyleSheets-assign')
        interp.emit('adoptset', *[x.name for x in value])
        return
    raise Unmodeled('host-document-assign-' + key)


def styleitems_get(interp, it, key, for_call):
    raise Unmodeled('host-style-items-' + key)


def params_get(interp, ps, key, for_call):
    if key == 'length' and not for_call:
        r = interp.new_reg()
        interp.emit('rpcount', r, ps.name)
        return Rt(r, 'n')
    if re.fullmatch(r'\d+', key) and not for_call:
        return HostParam(ps.name, int(key))
    raise Unmodeled('dom-FunctionParameters-' + key)


def param_get(interp, p, key, for_call):
    if key in ('name', 'type', 'defaultValue') and not for_call:
        r = interp.new_reg()
        interp.emit('rparam', r, p.name, str(p.index), key)
        return Rt(r, 'any')
    raise Unmodeled('dom-FunctionParameter-' + key)


HOST_GET = {HostStyleItems: styleitems_get, HostParams: params_get, HostParam: param_get, HostObj: obj_get, HostRuleList: rulelist_get, HostSheetList: sheetlist_get, HostDoc: doc_get, HostWindow: window_get, HostElem: elem_get, HostStyle: style_get, HostClassList: classlist_get, HostList: list_get, HostTest: test_get, HostMath: math_get, HostCSS: css_get}
def m_get_animations(root):
    """`Element.getAnimations(options)` and `Document.getAnimations()`: the animations (a static array) after a style update of the document; ``{subtree: true}`` includes the descendants."""
    def f(interp, a):
        interp.need_dom()
        subtree = False
        if len(a) > 1:
            raise Unmodeled('host-getAnimations-argument')
        if a:
            if not isinstance(a[0], JObj) or root == 'doc':
                raise Unmodeled('host-getAnimations-argument')
            for k, v in a[0].items():
                if k != 'subtree' or not isinstance(v, bool):
                    raise Unmodeled('host-getAnimations-option')
                subtree = v
        n = interp.new_node('g')
        interp.emit('ga', n, root, '', 'true' if subtree else 'false')
        return HostAnimList(n)
    return f


def alist_get(interp, lst, key, for_call):
    if re.fullmatch(r'\d+', key):
        n = interp.new_node('a')
        interp.emit('aat', n, lst.name, key)
        return HostAnim(n)
    if key == 'length':
        r = interp.new_reg()
        interp.emit('alen', r, lst.name)
        return Rt(r, 'n')
    if key == 'forEach' and for_call:
        return Native(lambda i, t, a: alist_each(i, lst, a), 'forEach')
    raise Unmodeled('animation-list-' + key)


def alist_each(interp, lst, args):
    """`animations.forEach(function (animation) {..})`: the number of animations is the library's, so the body is written once as the ops of a block (``aeach NODE LIST`` .. ``aend``) the runner runs for each
    animation of the list, with ``NODE`` the animation. The body is a function of the page with at most the one parameter, that leaves nothing behind that the evaluator would have to know (no assignment to a
    variable of the page, and to a member only of the animation itself), and the block is not inside another or under a guard."""
    parts = interp.handler_parts(args[0]) if len(args) == 1 else None
    if parts is None or interp.cur is None or interp.block_depth or interp.guard_depth:
        raise Unmodeled('host-forEach-argument')
    fn, param, body = parts   # (a function of more than one parameter, an index, is no function handler_parts reads)
    if fn.node[4]:
        raise Unmodeled('host-forEach-argument')
    declared = set()
    declared_names(body, declared)
    if param is not None:
        declared.add(param)
    def foreign_member(node):
        if isinstance(node, tuple):
            if node and node[0] in ('asg', 'upd'):
                t = node[2] if node[0] == 'asg' else node[3]
                if isinstance(t, tuple) and t[0] == 'mem' and t[1] != ('id', param):
                    return True
            return any(foreign_member(x) for x in node)
        if isinstance(node, list):
            return any(foreign_member(x) for x in node)
        return False
    interp.block_depth += 1
    try:
        safe = interp.guard_safe(body, declared) and not foreign_member(body)
    finally:
        interp.block_depth -= 1
    if not safe:
        raise Unmodeled('host-forEach-body')
    node = interp.new_node('a')
    interp.emit('aeach', node, lst.name)
    interp.block_depth += 1
    try:
        interp.call(args[0], UNDEF, [HostAnim(node)])
    except (AssertFail, JSThrow):
        raise Unmodeled('uncaught-in-callback')
    finally:
        interp.block_depth -= 1
    interp.emit('aend')
    return UNDEF


# what an Animation's members read as (the library says the value; `any` is a number, null, a string or undefined)
ANIM_READS = {'animationName': 'any', 'transitionProperty': 'any', 'playState': 's', 'pending': 'b', 'currentTime': 'any', 'id': 's', 'playbackRate': 'n', 'replaceState': 's'}   # `startTime` is read by no page of the model's: it is null until a frame the page does not control, and Firefox answers a pending one both ways
TIMING_READS = {'delay': 'n', 'endDelay': 'n', 'fill': 's', 'iterationStart': 'n', 'iterations': 'n', 'duration': 'any', 'direction': 's', 'easing': 's'}
COMPUTED_READS = dict(TIMING_READS, endTime='n', activeDuration='n', localTime='any', progress='any', currentIteration='any')
# the methods of Animation (animation.h): the call is an op, whose failure is the exception of the IDL the status names
ANIM_METHODS = {'play': 0, 'pause': 0, 'finish': 0, 'cancel': 0, 'reverse': 0, 'persist': 0, 'updatePlaybackRate': 1, 'commitStyles': 0}
# the members a page may set, and what a value of each may be (a number, or for the times also null)
ANIM_SETS = {'currentTime': 'time', 'startTime': 'time', 'playbackRate': 'number'}


def anim_call(interp, an, key):
    nargs = ANIM_METHODS[key]

    def call(i, a):
        i.need_dom()
        if len(a) < nargs:
            raise Unmodeled('animation-method-argument')   # a TypeError of the page
        args = []
        for v in a[:nargs]:
            if not (isinstance(v, float) or (isinstance(v, Rt) and v.kind in ('n', 'any'))):
                raise Unmodeled('animation-method-argument')
            args.append(operand(v))
        i.emit('am', an.name, key, *args)
        return UNDEF
    return BoundMethod(call)


def anim_get(interp, an, key, for_call):
    if key in ANIM_READS:
        r = interp.new_reg()
        interp.emit('aget', r, an.name, key)
        return Rt(r, ANIM_READS[key])
    if key == 'effect':
        interp.need_dom()
        n = interp.new_node('f')
        interp.emit('aeff', n, an.name)
        return HostEffect(n, True)
    if key in ANIM_METHODS:
        return anim_call(interp, an, key)
    if key in ('ready', 'finished'):
        interp.need_dom()
        r = interp.new_reg()
        interp.emit('pgen', r, an.name, key)
        return HostPromise(an.name, key, Rt(r, 'n'))
    if key == 'timeline':
        return HostTimeline('timeline')   # the document timeline: `timeline = ...` is not modeled, so an animation here has the one it was made with
    raise Unmodeled('animation-' + key)   # the other members (`onfinish`, `replaceState = ...`, `timeline = ...`) are not in the model's scoring yet


def anim_set(interp, an, key, value):
    if key == 'id' and isinstance(value, str):
        interp.emit('aset', an.name, 'id', value)
        return
    if key == 'timeline':
        interp.need_dom()
        if value is not None and not isinstance(value, HostTimeline):
            raise Unmodeled('animation-set-timeline')   # a scroll or view timeline, or a value that is not a timeline
        interp.emit('asettl', an.name, 'n' if value is None else 'd')
        return
    if key == 'effect':
        interp.need_dom()
        if value is not None and not isinstance(value, HostEffect):
            raise Unmodeled('animation-set-effect-value')   # a TypeError of the page: not an AnimationEffect
        interp.emit('aseteff', an.name, operand(value))
        return
    kind = ANIM_SETS.get(key)
    if kind:
        interp.need_dom()
        if value is None and kind == 'time':
            interp.emit('asetv', an.name, key, 'N:')
            return
        if isinstance(value, str):
            number = to_num(value)   # the conversion of the IDL (`CSSNumberish`, `double`): a string is read as a number
            if number != number:
                raise Unmodeled('animation-set-' + key + '-value')
            value = number
        if isinstance(value, float) or (isinstance(value, Rt) and value.kind in ('n', 'any')):
            interp.emit('asetv', an.name, key, operand(value))
            return
        raise Unmodeled('animation-set-' + key + '-value')   # a string or an object: the conversion of the IDL is the binding's
    raise Unmodeled('animation-set-' + key)


EFFECT_READS = {'composite': 's', 'iterationComposite': 's', 'pseudoElement': 'sn'}
EFFECT_SETS = {'composite', 'iterationComposite', 'pseudoElement'}


def effect_get(interp, ef, key, for_call):
    if key in ('getTiming', 'getComputedTiming'):
        which = 'timing' if key == 'getTiming' else 'computed'
        return BoundMethod(lambda i, a: HostTiming(ef.anim, which))
    interp.need_dom()
    if key in EFFECT_READS:
        r = interp.new_reg()
        interp.emit('eget', r, ef.anim, key)
        return Rt(r, EFFECT_READS[key])
    if key == 'target':
        n = interp.new_node('e')
        interp.emit('etarget', n, ef.anim)
        return HostElem(n, True)
    if key == 'getKeyframes':
        def f(i, a):
            n = i.new_node('k')
            i.emit('ekf', n, ef.anim)
            return HostKfList(n)
        return BoundMethod(f)
    if key == 'setKeyframes':
        def f(i, a):
            i.emit('esetkf', ef.anim, kf_json(a[0] if a else UNDEF))
            return UNDEF
        return BoundMethod(f)
    if key == 'updateTiming':
        def f(i, a):
            i.emit('eupdate', ef.anim, timing_json(a[0] if a else UNDEF))
            return UNDEF
        return BoundMethod(f)
    raise Unmodeled('animation-effect-' + key)


def effect_set(interp, ef, key, value):
    interp.need_dom()
    if key in EFFECT_SETS:
        if isinstance(value, Rt) or isinstance(value, Host) or isinstance(value, (JObj, JArr, Func)):
            raise Unmodeled('animation-effect-set-value')
        if key == 'pseudoElement' and value is UNDEF:
            value = None   # `DOMString?`: undefined is null
        # an enumeration attribute set to null or undefined is the string "null" or "undefined", which is not one of its values and is ignored
        interp.emit('eset', ef.anim, key, operand(value if value is None and key == 'pseudoElement' else to_str(value)))
        return
    if key == 'target':
        if value is not None and not isinstance(value, HostElem):
            raise Unmodeled('animation-effect-set-target')
        interp.emit('esettarget', ef.anim, operand(value))
        return
    raise Unmodeled('animation-effect-set-' + key)


def kflist_get(interp, lst, key, for_call):
    if re.fullmatch(r'\d+', key):
        return HostKfFrame(lst.name, key)
    if key == 'length':
        r = interp.new_reg()
        interp.emit('kflen', r, lst.name)
        return Rt(r, 'n')
    raise Unmodeled('animation-keyframes-' + key)


def kfframe_get(interp, fr, key, for_call):
    if key == 'hasOwnProperty':
        def f(i, a):
            if not a or not isinstance(a[0], str):
                raise Unmodeled('animation-keyframe-hasOwnProperty-argument')
            r = i.new_reg()
            i.emit('kfhas', r, fr.lst, fr.index, a[0])
            return Rt(r, 'b')
        return BoundMethod(f)
    if key in ('offset', 'computedOffset', 'easing', 'composite') or not for_call:
        r = interp.new_reg()
        interp.emit('kfget', r, fr.lst, fr.index, key)
        return Rt(r, 'any')
    raise Unmodeled('animation-keyframe-' + key)


# ---- the arguments of animate(), KeyframeEffect and updateTiming: what the page wrote, as the JSON the runner reads (Infinity and NaN as the bare words Python writes) ----------------

def js_dom_string(v):
    """The conversion of a value to a DOMString that the keyframes argument makes of a property value (a number, a boolean and null are their JavaScript string). `undefined` is the string "undefined"
    in the specification and a value an engine may skip: not written."""
    if isinstance(v, (Rt, Host, Func, JObj)) or v is UNDEF:
        raise Unmodeled('animate-argument-dynamic')
    return to_str(v)


def js_nullable_double(v):
    """`double?`: null and undefined are null; any other is converted to a number (which the library refuses when it is not finite)."""
    if v is None or v is UNDEF:
        return None
    if isinstance(v, (Rt, Host, Func, JObj, JArr)):
        raise Unmodeled('animate-argument-dynamic')
    return to_num(v)


def js_offset(v):
    """The `offset` of a keyframe: Web Animations 2 replaces the `double?` of the `*Keyframe` dictionaries by `(CSSNumberish? or TimelineRangeOffset or DOMString)`, and the conversion of the IDL
    union takes a number as the number, null and undefined as null and every other primitive (a string, a boolean) as a `DOMString`, which the library reads as a `<keyframe-selector>`
    (`{"s": "50%"}`: the runner calls gtext_anim_offset_parse(), and a string that is not one makes the keyframe invalid, a TypeError when it is processed). An object (a
    `TimelineRangeOffset`, a `CSSNumericValue`) is not modeled."""
    if v is None or v is UNDEF:
        return None
    if isinstance(v, (Rt, Host, Func, JObj, JArr)):
        raise Unmodeled('animate-argument-dynamic')
    if isinstance(v, float):
        return v
    return {'s': to_str(v)}


def js_double(v):
    if isinstance(v, (Rt, Host, Func, JObj, JArr)):
        raise Unmodeled('animate-argument-dynamic')
    return to_num(v)


def kf_frame(v):
    """An element of the array form: a keyframe-like object."""
    if v is None or v is UNDEF:
        return None
    if not isinstance(v, JObj):
        raise Unmodeled('animate-keyframe-type')   # a TypeError of the page: the element is neither null nor an object
    out = {'props': []}
    for k, x in v.items():
        if k == 'offset':
            out['offset'] = js_offset(x)
        elif k == 'easing':
            if x is not UNDEF:
                out['easing'] = js_dom_string(x)
        elif k == 'composite':
            if x is not UNDEF:
                out['composite'] = js_dom_string(x)
        else:
            if isinstance(x, (JArr, JObj)):
                raise Unmodeled('animate-keyframe-property-value')
            out['props'].append([k, js_dom_string(x)])
    return out


def kf_json(v):
    """The `keyframes` argument: null, an array of keyframe-like objects, or a property-indexed object."""
    if v is None or v is UNDEF:
        return json.dumps({'k': 'null'})
    if isinstance(v, JArr):
        return json.dumps({'k': 'array', 'frames': [kf_frame(x) for x in v]})
    if isinstance(v, JObj):
        out = {'k': 'indexed', 'offset': [], 'easing': [], 'composite': [], 'props': []}
        for k, x in v.items():
            if k == 'offset':
                out['offset'] = [js_offset(y) for y in x] if isinstance(x, JArr) else ([] if x is UNDEF else [js_offset(x)])
            elif k == 'easing':
                out['easing'] = [js_dom_string(y) for y in x] if isinstance(x, JArr) else ([] if x is UNDEF else [js_dom_string(x)])
            elif k == 'composite':
                out['composite'] = [js_dom_string(y) for y in x] if isinstance(x, JArr) else ([] if x is UNDEF else [js_dom_string(x)])
            elif isinstance(x, JArr):
                out['props'].append([k, [js_dom_string(y) for y in x]])
            elif isinstance(x, JObj):
                raise Unmodeled('animate-keyframe-property-value')
            else:
                out['props'].append([k, [js_dom_string(x)]])
        return json.dumps(out)
    raise Unmodeled('animate-keyframes-type')


TIMING_NUMBERS = ('delay', 'endDelay', 'iterationStart', 'iterations')
TIMING_STRINGS = ('fill', 'direction', 'easing')


def timing_dict(v, out):
    """The members of `EffectTiming` a dictionary has (undefined is absent): numbers as numbers, the enumerations and the easing as strings, `duration` as a number or the string it is."""
    for k, x in v.items():
        if x is UNDEF:
            continue
        if k in TIMING_NUMBERS:
            out[k] = js_double(x)
        elif k == 'duration':
            if isinstance(x, (Rt, Host, Func, JObj, JArr)):
                raise Unmodeled('animate-argument-dynamic')
            # `(unrestricted double or DOMString)`: only a Number is a number; null and a boolean are converted as strings ("null", "true"), which the model refuses as the TypeError the page gets
            out[k] = to_num(x) if isinstance(x, float) else to_str(x)
        elif k in TIMING_STRINGS:
            out[k] = js_dom_string(x)
    return out


def timing_json(v):
    """The argument of `updateTiming()`."""
    if v is UNDEF or v is None:
        return json.dumps({'timing': {}})
    if not isinstance(v, JObj):
        raise Unmodeled('animate-options-type')
    return json.dumps({'timing': timing_dict(v, {})})


def options_json(v):
    """The `options` argument of `animate()` and the constructor of `KeyframeEffect`: a number (the duration), or a dictionary."""
    if v is UNDEF:
        return json.dumps({'timing': {}})
    if isinstance(v, float):
        return json.dumps({'timing': {'duration': v}})
    if not isinstance(v, JObj):
        raise Unmodeled('animate-options-type')
    out = {'timing': timing_dict(v, {})}
    for k, x in v.items():
        if x is UNDEF:
            continue
        if k in ('composite', 'iterationComposite'):
            out[k] = js_dom_string(x)
        elif k == 'pseudoElement':
            out[k] = None if x is None else js_dom_string(x)
        elif k == 'timeline':
            raise Unmodeled('animate-options-timeline')
        elif k in ('rangeStart', 'rangeEnd', 'trigger'):
            raise Unmodeled('animate-options-' + k)
    return json.dumps(out)


def m_animate(el):
    def f(interp, a):
        interp.need_dom()
        if not a:
            raise Unmodeled('animate-arguments')   # a TypeError of the page: keyframes is required
        n = interp.new_node('a')
        options = a[1] if len(a) > 1 else UNDEF
        interp.emit('anew', n, operand(el), kf_json(a[0]), options_json(options))
        if isinstance(options, JObj) and options.get('id', UNDEF) is not UNDEF:
            interp.emit('aset', n, 'id', js_dom_string(options['id']))   # `KeyframeAnimationOptions.id`: "assign the id member of options to animation's id attribute"
        return HostAnim(n)
    return f


def timing_get(interp, t, key, for_call):
    reads = TIMING_READS if t.which == 'timing' else COMPUTED_READS
    if key in reads:
        r = interp.new_reg()
        interp.emit('tget', r, t.anim, t.which, key)
        return Rt(r, reads[key])
    raise Unmodeled('animation-timing-' + key)


HOST_GET.update({HostAnimList: alist_get, HostAnim: anim_get, HostEffect: effect_get, HostTiming: timing_get, HostKfList: kflist_get, HostKfFrame: kfframe_get})


def event_get(interp, ev, key, for_call):
    if ev.poisoned:
        raise Unmodeled('event-after-sort')
    if ev.etype in ANIMATION_EVENTS and key in ('animationName', 'propertyName'):
        return ev.fields['propertyName'] if key == 'animationName' else UNDEF
    if ev.etype in TRANSITION_EVENTS and key == 'animationName':
        return UNDEF
    if key in ev.fields:
        return ev.fields[key]
    raise Unmodeled('dom-event-' + key)


def timeline_get(interp, tl, key, for_call):
    if key == 'currentTime':
        r = interp.new_reg()
        interp.emit('tlnow', r)
        return Rt(r, 'n', True)
    raise Unmodeled('dom-timeline-' + key)


HOST_SET = {HostObj: obj_set, HostDoc: doc_set, HostWindow: window_set, HostElem: elem_set, HostStyle: style_set, HostAnim: anim_set, HostEffect: effect_set}

# ---- Typed OM (css-typed-om-1): the objects of the page that the library holds --------------------------------------------------------------------------------------------------

def typed_arg(interp, v):
    """The operand of an argument of a Typed OM call: a constant, a register, an element, an array of them (``yarr``) or a dictionary of them (``yobj``)."""
    if isinstance(v, JArr):
        r = interp.new_reg()
        interp.emit('yarr', r, *[typed_arg(interp, x) for x in v])
        return 'r:' + r
    if isinstance(v, JObj):
        r = interp.new_reg()
        fields = []
        for k, x in v.items():
            fields += [str(k), typed_arg(interp, x)]
        interp.emit('yobj', r, *fields)
        return 'r:' + r
    if isinstance(v, (Func, Native, HostCtor)):
        raise Unmodeled('typed-om-function-argument')
    return operand(v)


TYPED_PARENT = {'CSSKeywordValue': 'CSSStyleValue', 'CSSNumericValue': 'CSSStyleValue', 'CSSUnitValue': 'CSSNumericValue', 'CSSMathValue': 'CSSNumericValue', 'CSSMathSum': 'CSSMathValue',
                'CSSMathProduct': 'CSSMathValue', 'CSSMathNegate': 'CSSMathValue', 'CSSMathInvert': 'CSSMathValue', 'CSSMathMin': 'CSSMathValue', 'CSSMathMax': 'CSSMathValue', 'CSSMathClamp': 'CSSMathValue',
                'CSSUnparsedValue': 'CSSStyleValue', 'CSSVariableReferenceValue': None, 'CSSImageValue': 'CSSStyleValue', 'CSSTransformValue': 'CSSStyleValue', 'CSSTranslate': 'CSSTransformComponent',
                'CSSRotate': 'CSSTransformComponent', 'CSSScale': 'CSSTransformComponent', 'CSSSkew': 'CSSTransformComponent', 'CSSSkewX': 'CSSTransformComponent', 'CSSSkewY': 'CSSTransformComponent',
                'CSSPerspective': 'CSSTransformComponent', 'CSSMatrixComponent': 'CSSTransformComponent', 'CSSColorValue': 'CSSStyleValue', 'CSSRGB': 'CSSColorValue', 'CSSHSL': 'CSSColorValue',
                'CSSHWB': 'CSSColorValue', 'CSSLab': 'CSSColorValue', 'CSSLCH': 'CSSColorValue', 'CSSOKLab': 'CSSColorValue', 'CSSOKLCH': 'CSSColorValue', 'CSSColor': 'CSSColorValue',
                'DOMMatrix': 'DOMMatrixReadOnly', 'StylePropertyMap': 'StylePropertyMapReadOnly'}


def typed_is_a(cls, ancestor):
    """`value instanceof ancestor` of an object made as `cls`: the interfaces of the Typed OM inherit as the IDL says."""
    while cls is not None:
        if cls == ancestor:
            return True
        cls = TYPED_PARENT.get(cls)
    return False


def typed_new(interp, name, args):
    """`new CSSUnitValue(1, 'px')` and the other constructors: the runner makes the object (an illegal constructor, a type that does not fit, is the TypeError of the page)."""
    r = interp.new_reg()
    interp.emit('ynew', r, name, *[typed_arg(interp, a) for a in args])
    known = None
    if name == 'CSSUnitValue' and len(args) == 2 and isinstance(args[0], float) and isinstance(args[1], str):
        known = {'value': args[0], 'unit': args[1].lower()}   # a unit is ASCII lower case in the object (`new CSSUnitValue(1, 'Hz').unit` is 'hz')
    elif name == 'CSSKeywordValue' and len(args) == 1 and isinstance(args[0], str):
        known = {'value': args[0]}
    return Rt(r, 'T', made=True, cls=name, known=known, count=len(args[0]) if name in ('CSSTransformValue', 'CSSUnparsedValue') and len(args) == 1 and isinstance(args[0], JArr) else None)


def typed_get(interp, obj, key, for_call):
    if obj.known is not None and not obj.dirty and not for_call and key in obj.known and key != 'numbers':
        return obj.known[key]   # the page wrote it and no one has changed it
    if key == 'constructor' and not for_call:
        r = interp.new_reg()
        interp.emit('yclass', r, operand(obj))
        return JObj(name=Rt(r, 's'))
    if for_call:
        if key in ('forEach', 'map', 'filter', 'some', 'every', 'find', 'reduce'):
            raise Unmodeled('typed-om-callback-method')   # the callback runs for each item of a list only the library knows the length of
        def call(i, a, key=key):
            r = i.new_reg()
            i.emit('ycall', r, operand(obj), key, *[typed_arg(i, x) for x in a])
            return Rt(r, 's' if key in TYPED_STRING_METHODS else 'T')
        return BoundMethod(call)
    if re.fullmatch(r'-?\d+', key):
        r = interp.new_reg()
        interp.emit('yidx', r, operand(obj), key)
        return Rt(r, 'T')
    if key in ('then', 'catch', 'finally', 'size_') or key.startswith('@@'):
        raise Unmodeled('typed-om-member-' + key)
    r = interp.new_reg()
    interp.emit('yget', r, operand(obj), key)
    return Rt(r, 'T')


def typed_set(interp, obj, key, value):
    interp.need_test_or_top()
    obj.dirty = True
    if isinstance(key, float):
        interp.emit('yidxset', operand(obj), js_num_str(key), typed_arg(interp, value))
        return
    interp.emit('yset', operand(obj), to_str(key), typed_arg(interp, value))


def ctor_get(interp, h, key, for_call):
    """A static member of a Typed OM interface: `CSSStyleValue.parse`, `CSSNumericValue.parse`, `CSSColorValue.parse`."""
    if h.name in TYPED_CLASSES and key in ('parse', 'parseAll'):
        def call(i, a, key=key, name=h.name):
            r = i.new_reg()
            i.emit('yst', r, name, key, *[typed_arg(i, x) for x in a])
            return Rt(r, 'T')
        return BoundMethod(call)
    if h.name in TYPED_CLASSES and key == 'name':
        return h.name
    raise Unmodeled('host-member')


def _typed_assert(op):
    def native(self, interp, this, a):
        self.need_test()
        if len(a) < 2:
            raise Unmodeled('typed-om-assert-arity')
        extra = [typed_arg(self, x) for x in a[2:3]]
        self.emit(op, typed_arg(self, a[0]), typed_arg(self, a[1]), *extra)
        return UNDEF
    return native


Interp.n_assert_style_value_equals = _typed_assert('yassert_sv_eq')
Interp.n_assert_style_value_array_equals = _typed_assert('yassert_sv_arr')
Interp.n_assert_style_value_array_unordered_equals = _typed_assert('yassert_sv_unordered')
Interp.n_assert_numeric_type_equals = _typed_assert('yassert_nt')
Interp.n_assert_color_channel_approx_equals = _typed_assert('yassert_channel')
Interp.n_assert_matrix_approx_equals = _typed_assert('yassert_matrix')
Interp.need_test_or_top = lambda self: None


def elem_typed_get(interp, el, key, for_call):
    """`element.attributeStyleMap` and `element.computedStyleMap()`: the StylePropertyMap of the element's inline declaration, and of its computed one (the runner reads the declaration)."""
    if key == 'attributeStyleMap' and not for_call:
        interp.need_dom()
        s = interp.new_node('s')
        interp.emit('style', s, el.name)
        r = interp.new_reg()
        interp.emit('ymap', r, s, 'declared')
        return Rt(r, 'T')
    if key == 'computedStyleMap' and for_call:
        def call(i, a):
            i.need_dom()
            s = i.new_node('s')
            i.emit('gcs', s, el.name, '')
            r = i.new_reg()
            i.emit('ymap', r, s, 'computed')
            return Rt(r, 'T')
        return BoundMethod(call)
    return None


HOST_GET[HostCtor] = ctor_get
HOST_GET[HostFmap] = fmap_get
HOST_GET[HostFmapIterator] = fmap_iterator_get


# ---- promises, async functions and the event loop of a promise_test ----------------------------------------------------------------------------

class JPromise:
    """A promise of the page's script. ``wait`` is set on the promise of a host wait (an event, a frame, a timer): only the runner can end that one, by the op the turn of the loop writes."""
    __slots__ = ('state', 'value', 'reactions', 'locked', 'wait')

    def __init__(self):
        self.state = 'pending'    # pending | fulfilled | rejected
        self.value = UNDEF        # the value, or for a rejection the JSThrow that rejected it
        self.reactions = []       # (on_ok, on_err): Python callables taking the value or the JSThrow, queued as jobs when the promise settles
        self.locked = False       # a resolve function has run: a later one does nothing (a promise resolved with a thenable is locked and still pending)
        self.wait = None


class ResolveFn(Native):
    """The resolve or reject function an executor is given; ``promise`` is the promise it settles."""

    def __init__(self, loop, promise, reject):
        Native.__init__(self, self.call_it, 'reject' if reject else 'resolve')
        self.loop = loop
        self.promise = promise
        self.reject = reject

    def call_it(self, interp, this, args):
        v = args[0] if args else UNDEF
        if self.reject and interp.block_depth:
            # the rejection of the page's promise by a listener's body: the await of the page throws, and the test fails with the harness's message for a rejection with a value
            if not isinstance(v, str):
                raise Unmodeled('host-block-reject-value')
            interp.emit('hfail', 'promise_test: Unhandled rejection with value: ' + fmt_value(v))
            return UNDEF
        if interp.block_depth:
            raise Unmodeled('host-block-resolve')   # a listener of every dispatch that resolves a promise: the program would have to know which dispatch
        if self.reject:
            self.loop.reject(self.promise, JSThrow(v))
        else:
            self.loop.resolve(self.promise, v)
        return UNDEF


class RawFn:
    """A handler of the evaluator's own that takes the value, or for a rejection the JSThrow that rejected (so that an assertion failure keeps its identity through a `finally`)."""

    def __init__(self, fn):
        self.fn = fn


class StepFunc:
    """`t.step_func(f)` and `t.unreached_func(message)`: a function that runs f (or fails the test) with the test as `this`."""

    def __init__(self, fn, unreached=None):
        self.fn = fn
        self.unreached = unreached


class HostWait:
    """What the page waits for that happens when time passes. kind: ``raf`` (a requestAnimationFrame callback), ``frames`` (waitForAnimationFrames), ``timer`` (setTimeout), ``event`` (an EventWatcher's
    wait_for), ``eventonce`` (a once listener that resolves a promise)."""

    def __init__(self, kind, **kw):
        self.kind = kind
        self.pending = True
        self.__dict__.update(kw)


class HostEvent(Host):
    """An event the runner dispatched: the registers its fields were read into."""

    def __init__(self, name, fields, etype=None):
        Host.__init__(self, name)
        self.fields = fields
        self.etype = etype      # the type the wait was for (a TransitionEvent has `propertyName`, an AnimationEvent `animationName`; the runner's register holds the name of the property or the animation)
        self.poisoned = False   # the helper that sorts an array of events sorts it in place: the page's array is no longer in the order the evaluator has


class HostWatcher(Host):
    """An EventWatcher: the element, and whether a wait_for is outstanding."""

    def __init__(self, name, element, types, timeout):
        Host.__init__(self, name)
        self.element = element
        self.types = types
        self.timeout = timeout
        self.waiting = False
        self.budget = None   # the frames of its timeout, which are the same for each wait_for (the replay gives the watcher one)


class HostTimeline(Host):
    pass


def cell_get(interp, cell, key, for_call):
    if cell.kind == 'a' and key == 'push' and for_call and interp.block_depth:
        def push(i, a):
            if len(a) != 1:
                raise Unmodeled('host-cell-push-arguments')
            i.emit('hpush', cell.name, operand(a[0]))
            return UNDEF
        return BoundMethod(push)
    if cell.kind == 'a' and key == 'length':
        r = interp.new_reg()
        interp.emit('clen', r, cell.name)
        return Rt(r, 'n')
    raise Unmodeled('host-cell-' + key)


HOST_GET.update({HostCell: cell_get, HostWatcher: lambda i, h, k, c: i.watcher_get(h, k, c), HostEvent: event_get, HostTimeline: timeline_get,
                 HostPromise: lambda i, h, k, c: i.loop.promise_member(i.loop.promise_resolve(h), k)})
TRANSITION_EVENTS = ('transitionrun', 'transitionstart', 'transitionend', 'transitioncancel')
ANIMATION_EVENTS = ('animationstart', 'animationiteration', 'animationend', 'animationcancel')   # `animationName` is read as the register `propertyName` is
EVENT_FIELDS = (('type', 's'), ('propertyName', 's'), ('elapsedTime', 'n'), ('pseudoElement', 's'))
FRAME_CAP = 625   # frames of 16 ms: the ten seconds after which the harness gives up on a test


def exc_value(x):
    """The JavaScript value of what a rejection holds: an assertion failure as the error the page sees, a thrown value as it was thrown."""
    if isinstance(x, AssertFail):
        return JObj(message=x.value, name='AssertionError')
    if isinstance(x, JSThrow):
        return x.value
    return x


class Coro:
    """An async function in the middle of its body: the body runs in a thread of its own that is handed control, and hands it back, at each ``await`` (one thread runs at any time, so the
    evaluator needs no locks)."""

    sized = False   # the stack size of the threads has been set

    def __init__(self, loop, call, promise):
        self.loop = loop
        self.call = call
        self.promise = promise
        self.to_co = threading.Semaphore(0)
        self.to_main = threading.Semaphore(0)
        self.done = False
        self.result = None
        self.sent = None
        self.depth = 0
        self.try_depth = 0
        self.guard_depth = 0
        self.outer = None

    def enter(self):
        it = self.loop.it
        self.outer = (it.depth, it.try_depth, it.guard_depth, self.loop.current)
        it.depth, it.try_depth, it.guard_depth, self.loop.current = self.depth, self.try_depth, self.guard_depth, self

    def leave(self):
        it = self.loop.it
        self.depth, self.try_depth, self.guard_depth = it.depth, it.try_depth, it.guard_depth
        it.depth, it.try_depth, it.guard_depth, self.loop.current = self.outer

    def body(self):
        try:
            self.result = ('ok', self.call())
        except BaseException as e:   # an Unmodeled or a throw: the main thread decides which
            self.result = ('exc', e)
        self.done = True
        self.to_main.release()

    def start(self):
        if not Coro.sized:
            threading.stack_size(64 * 1024 * 1024)
            Coro.sized = True
        self.loop.live += 1
        t = threading.Thread(target=self.body, daemon=True)
        self.enter()
        t.start()
        self.to_main.acquire()
        self.leave()
        self.finish()

    def resume(self, kind, value):
        self.sent = (kind, value)
        self.enter()
        self.to_co.release()
        self.to_main.acquire()
        self.leave()
        self.finish()

    def suspend(self):
        """Called in the body's thread: give control back; return what resume() sent."""
        self.to_main.release()
        self.to_co.acquire()
        return self.sent

    def finish(self):
        if not self.done:
            return
        kind, v = self.result
        self.loop.live -= 1
        self.done = False   # finish runs once
        self.result = None
        if kind == 'ok':
            self.loop.resolve(self.promise, v)
        elif isinstance(v, JSThrow):
            self.loop.reject(self.promise, v)
        else:
            raise v


class Loop:
    """The event loop of the scoring interpreter: microtasks (promise jobs) in order, and the waits of the page that only passing time ends. A promise_test runs until its promise settles:
    the microtasks run, and when none is left, one *turn* ends a wait by writing the op that makes the runner let that time pass; what the page does next is what follows that op in the program.

    A turn ends one wait, or all the frame callbacks of one frame. When the runner has to decide which of two waits ends first (an event and a frame, two timers), the program would have to
    branch on a fact only the library knows, so that is ``Unmodeled('concurrent-waits')``; the runner never sees it."""

    def __init__(self, it):
        self.it = it
        self.micro = collections.deque()
        self.waits = []
        self.capture = None
        self.current = None
        self.ids = 0
        self.live = 0   # async functions that have started and not finished (suspended at an await)
        self.body_live = False   # a listener with a body, not `once`, has run for the event the page waited for: it would run again at the next one

    def reset(self):
        self.micro.clear()
        self.waits = []
        self.capture = None
        self.current = None
        self.live = 0
        self.body_live = False

    def outstanding(self):
        """Whether something the page started would still run after the code that is ending (a callback, a promise job, a suspended async function): the evaluator would drop it, and a page that has
        one is not read."""
        return bool(self.micro) or self.live > 0 or any(w.pending for w in self.waits)

    # ---- promises ----
    def settle(self, p, state, value):
        if p.state != 'pending':
            return
        p.state = state
        p.value = value
        reactions, p.reactions = p.reactions, []
        for r in reactions:
            self.schedule(r, p)

    def schedule(self, reaction, p):
        on_ok, on_err = reaction
        if p.state == 'fulfilled':
            self.micro.append(lambda: on_ok(p.value))
        else:
            self.micro.append(lambda: on_err(p.value))

    def reject(self, p, exc):
        if p.locked:   # a resolve function has run (the already-resolved flag): a later reject does nothing, even while a promise it was resolved with is pending
            return
        p.locked = True
        self.settle(p, 'rejected', exc)

    def resolve(self, p, v):
        if p.locked:
            return
        p.locked = True
        self.resolve_locked(p, v)

    def resolve_locked(self, p, v):
        if v is p:
            self.settle(p, 'rejected', JSThrow('Chaining cycle detected for promise', 'TypeError'))
        elif isinstance(v, JPromise):
            self.micro.append(lambda: self.on_settled(v, lambda x: self.resolve_locked(p, x), lambda r: self.settle(p, 'rejected', r)))
        elif isinstance(v, JObj) and isinstance(v.get('then'), (Func, Native)):
            raise Unmodeled('js-thenable')
        else:
            self.settle(p, 'fulfilled', v)

    def on_settled(self, p, on_ok, on_err):
        """PerformPromiseThen with Python callables: they run as a job once p has settled."""
        if p.state == 'pending':
            p.reactions.append((on_ok, on_err))
        else:
            self.schedule((on_ok, on_err), p)

    def then(self, p, on_ok, on_err):
        """``p.then(on_ok, on_err)`` with JavaScript functions (or anything else, which passes the outcome on)."""
        d = JPromise()

        def run(handler, arg, passes):
            if isinstance(handler, RawFn):
                try:
                    self.resolve_locked(d, handler.fn(arg))
                except JSThrow as t:
                    self.settle(d, 'rejected', t)
            elif isinstance(handler, (Func, Native, StepFunc)):
                try:
                    self.resolve_locked(d, self.it.call(handler, UNDEF, [arg]))
                except JSThrow as t:
                    self.settle(d, 'rejected', t)
            elif passes:
                self.resolve_locked(d, arg)
            else:
                self.settle(d, 'rejected', arg)
        d.locked = True
        self.on_settled(p, lambda v: run(on_ok, v, True), lambda r: run(on_err, r if isinstance(on_err, RawFn) else exc_value(r), False) if isinstance(on_err, (Func, Native, StepFunc, RawFn)) else run(None, r, False))
        return d

    def promise_resolve(self, v):
        if isinstance(v, JPromise):
            return v
        if isinstance(v, HostPromise):
            return self.wait_promise('hostpromise', host=v, expect='')
        p = JPromise()
        self.resolve(p, v)
        return p

    def new_promise(self, executor):
        p = JPromise()
        if not isinstance(executor, (Func, Native)):
            raise JSThrow('Promise resolver is not a function', 'TypeError')
        try:
            self.it.call(executor, UNDEF, [ResolveFn(self, p, False), ResolveFn(self, p, True)])
        except JSThrow as t:
            self.reject(p, t)
        return p

    def combinator(self, kind, items):
        if not isinstance(items, JArr):
            raise Unmodeled('js-Promise-' + kind + '-iterable')
        result = JPromise()
        ps = [self.promise_resolve(x) for x in items]
        if kind == 'race':
            if sum(1 for p in ps if p.state == 'pending') > 1:
                raise Unmodeled('concurrent-waits')   # which of two promises that only time settles comes first is a fact of the library
            for p in ps:
                self.on_settled(p, lambda v: self.resolve(result, v), lambda r: self.reject(result, r))
            return result
        values = [UNDEF] * len(ps)
        left = [len(ps)]
        if not ps:
            self.resolve(result, JArr())
            return result

        def ok(i):
            def f(v):
                values[i] = v
                left[0] -= 1
                if left[0] == 0:
                    self.resolve(result, JArr(values))
            return f
        for i, p in enumerate(ps):
            self.on_settled(p, ok(i), lambda r: self.reject(result, r))
        return result

    def promise_member(self, p, key):
        if key == 'then':
            return BoundMethod(lambda i, a: self.then(p, a[0] if a else UNDEF, a[1] if len(a) > 1 else UNDEF))
        if key == 'catch':
            return BoundMethod(lambda i, a: self.then(p, UNDEF, a[0] if a else UNDEF))
        if key == 'finally':
            def fin(i, a):
                f = a[0] if a else UNDEF
                if not isinstance(f, (Func, Native, StepFunc)):
                    return self.then(p, f, f)

                def value_thunk(v):
                    return RawFn(lambda _: v)

                def thrower(raw):
                    def throw(_):
                        raise raw
                    return RawFn(throw)

                # Promise.prototype.finally: p.then(thenFinally, catchFinally), where each calls f, resolves what it returns and answers promise.then(valueThunk | thrower): the jobs this adds
                # to the chain are part of the order a page can see
                def then_finally(v):
                    rp = self.promise_resolve(i.call(f, UNDEF, []))
                    return self.then(rp, value_thunk(v), UNDEF)

                def catch_finally(raw):
                    rp = self.promise_resolve(i.call(f, UNDEF, []))
                    return self.then(rp, thrower(raw), UNDEF)
                return self.then(p, RawFn(then_finally), RawFn(catch_finally))
            return BoundMethod(fin)
        raise Unmodeled('js-Promise-' + key)

    def promise_static(self, key):
        if key == 'resolve':
            return BoundMethod(lambda i, a: self.promise_resolve(a[0] if a else UNDEF))
        if key == 'reject':
            def rej(i, a):
                p = JPromise()
                self.reject(p, JSThrow(a[0] if a else UNDEF))
                return p
            return BoundMethod(rej)
        if key in ('all', 'race'):
            return BoundMethod(lambda i, a: self.combinator(key, a[0] if a else UNDEF))
        raise Unmodeled('js-Promise-' + key)

    # ---- async functions ----
    def start_async(self, fn, this, args):
        p = JPromise()
        co = Coro(self, lambda: self.it.call(fn, this, args, True), p)
        co.start()
        return p

    def await_value(self, v):
        co = self.current
        if co is None:
            raise Unmodeled('js-await-outside-async')
        if self.it.try_depth > 0 or self.it.guard_depth > 0:
            raise Unmodeled('await-in-guarded-region')   # the ops of whatever runs while this function waits would land inside the region the runner runs or skips
        p = self.promise_resolve(v)
        self.on_settled(p, lambda x: co.resume('ok', x), lambda r: co.resume('err', r))
        kind, value = co.suspend()
        if kind == 'err':
            raise value
        return value

    # ---- the loop ----
    def drain(self):
        while self.micro:
            self.it.tick()
            self.micro.popleft()()

    def drive(self, p):
        """Run until the promise settles."""
        while True:
            self.drain()
            if p.state != 'pending':
                return
            self.turn()

    def add_wait(self, w):
        if self.capture is not None:
            self.capture.append(w)
        else:
            self.waits.append(w)
        return w

    def wait_promise(self, kind, **kw):
        p = JPromise()
        p.wait = self.add_wait(HostWait(kind, promise=p, **kw))
        return p

    def turn(self):
        if self.body_live:
            raise Unmodeled('listener-body-outlives-its-wait')   # time would pass with the body of a listener still registered, whose ops the program does not have for the events that come
        waits = [w for w in self.waits if w.pending]
        if not waits:
            raise Unmodeled('promise-never-settles')
        # A wait_for() the page has called and awaits later (``const all = watcher.wait_for(...); await animation.ready; ...; await all``) is *armed*: the call is an op (`earm`, put where the page
        # made it) and the await is another (`ecoll`); what the runner lets time pass for in between is the other wait, and the events that come are the watcher's, which is waiting. The waits
        # that end first are the ones something awaits: a promise nothing has reacted to is not what the page is held up on. Two waits that could end in either order and are not an event wait still
        # need the program to branch on a fact of the library (``concurrent-waits``).
        ev = [w for w in waits if w.kind == 'event']
        if ev:
            held = [w for w in waits if w.kind != 'event' and (getattr(w, 'promise', None) is None or w.promise.reactions)]
            if held:
                for w in ev:
                    self.arm(w)
                waits = held
            elif len(ev) > 1 or ev[0].armed:
                for w in ev:
                    self.arm(w)
                ev.sort(key=lambda w: not w.promise.reactions)   # the one the page awaits first (a stable sort keeps the order of the calls)
                self.run_event_wait(ev[0])
                self.waits = [w for w in self.waits if w.pending]
                return
        events = [w for w in waits if w.kind in ('event', 'eventonce')]
        frames = [w for w in waits if w.kind in ('raf', 'frames')]
        timers = [w for w in waits if w.kind == 'timer']
        hosts = [w for w in waits if w.kind == 'hostpromise']
        if hosts:
            # a promise of an Animation settles when the model settles it, which the runner decides by letting frames pass; it is the only wait the program can be waiting on, since an event or a frame that
            # could end first would need the program to branch on a fact of the library
            if len(hosts) != len(waits):
                raise Unmodeled('concurrent-waits')
            self.run_host_wait(hosts[0])
        elif events:
            if len(waits) != 1:
                raise Unmodeled('concurrent-waits')
            self.run_event_wait(events[0])
        elif timers:
            if frames or len(timers) != 1:
                raise Unmodeled('concurrent-waits')
            self.run_timer(timers[0])
        else:
            self.run_frame(frames)
        self.waits = [w for w in self.waits if w.pending]

    def arm(self, w):
        """Make the call of a wait_for() an op of its own, at the place the page called it (the op was not written then: a wait the page awaits at once is the one op `ewait`)."""
        if w.armed:
            return
        it = self.it
        w.armed = True
        n = len(w.types)
        it.ops.insert(w.op_pos, ('earm', w.watcher.name, str(w.budget), 'all' if w.record_all else 'first', str(n)) + tuple(w.types))
        for o in self.waits:
            if o is not w and o.kind == 'event' and not o.armed and o.op_pos >= w.op_pos:
                o.op_pos += 1

    def run_task(self, fn, *args):
        """A task: a callback of the page, then the microtask checkpoint."""
        try:
            self.it.call(fn, UNDEF, list(args))
        except AssertFail as a:
            self.it.emit('fail', a.value)
            raise Unmodeled('uncaught-in-callback')
        except JSThrow:
            raise Unmodeled('uncaught-in-callback')
        self.drain()

    def run_frame(self, frames):
        it = self.it
        r = it.new_reg()
        it.emit('frame', r)
        ts = Rt(r, 'n')
        for w in frames:
            if w.kind == 'raf':
                w.pending = False
                self.run_task(w.callback, ts)
            else:
                if w.on_frame is not None:
                    self.run_task(w.on_frame)
                w.count -= 1
                if w.count <= 0:
                    w.pending = False
                    self.resolve(w.promise, UNDEF)
                    self.drain()
                else:
                    # the helper asks for the next frame after its callback has run: behind any callback that one registered
                    self.waits.remove(w)
                    self.waits.append(w)

    def run_host_wait(self, w):
        """The wait for a promise of an Animation: the runner lets time pass until the generation has settled (``pwait``); the page goes on if it was fulfilled, or if it was rejected and the page
        expected it (`promise_rejects_dom`), and the test fails otherwise (the await of a rejected promise throws, and nothing of the page catches it)."""
        it = self.it
        h = w.host
        it.emit('pwait', h.anim, h.which, operand(h.gen), w.expect, *([w.reg] if getattr(w, 'reg', None) else []))
        w.pending = False
        self.resolve(w.promise, HostAnim(h.anim) if not w.expect else UNDEF)
        self.drain()

    def run_timer(self, w):
        it = self.it
        w.pending = False
        it.emit('advance', fmt_ms(w.ms))
        self.run_task(w.callback)

    def run_event_wait(self, w):
        it = self.it
        if w.kind == 'eventonce':
            regs = [it.new_reg() for _ in EVENT_FIELDS]
            it.emit('ewaito', w.element, w.type, *regs)
            for op in getattr(w, 'after', ()):
                it.emit(*op)   # the removals the once listener made as the event came
            w.pending = False
            event = HostEvent(it.new_node('v'), {n: Rt(r, k) for (n, k), r in zip(EVENT_FIELDS, regs)}, w.type)
            if getattr(w, 'handler', None) is not None:
                if w.persistent:
                    self.body_live = True
                self.run_task(w.handler, event)   # the listener's body, as the event comes: its ops are the program's here, and its `resolve()` settles the promise
                return
            self.resolve(w.promise, event)
            self.drain()
            return
        n = len(w.types)
        groups = [[it.new_reg() for _ in EVENT_FIELDS] for _ in range(n)]
        if w.armed:
            it.emit('ecoll', w.watcher.name, n, *[r for g in groups for r in g])
        else:
            it.emit('ewait', w.watcher.name, w.budget, 'all' if w.record_all else 'first', n, *w.types, *[r for g in groups for r in g])
        w.pending = False
        w.watcher.waiting = False
        evs = [HostEvent(it.new_node('v'), {fn: Rt(r, k) for (fn, k), r in zip(EVENT_FIELDS, g)}, w.types[j]) for j, g in enumerate(groups)]
        self.resolve(w.promise, JArr(evs) if w.record_all else evs[-1])
        self.drain()


def fmt_ms(ms):
    return repr(float(ms)) if ms != int(ms) else str(int(ms))


def forbidden_message(handler):
    """The message of a handler that only calls ``assert_unreached(message)``, else None: the one shape of an event listener the evaluator can write as an op (the runner fails the test if the event
    is dispatched at the element, as the handler's assertion would), since a handler that does anything else is a branch on a fact only the library knows."""
    if isinstance(handler, StepFunc):
        if handler.unreached is not None:
            return handler.unreached
        handler = handler.fn
    if not isinstance(handler, Func):
        return None
    node = handler.node
    body = node[2]
    if len(body) != 1:
        return None
    st = body[0]
    call = None
    if st[0] in ('expr', 'ret') and isinstance(st[1], tuple) and st[1][0] == 'call':
        call = st[1]
    if call is None or call[1] != ('id', 'assert_unreached') or len(call[2]) > 1:
        return None
    if not call[2]:
        return 'assert_unreached: Reached unreachable code'
    if call[2][0][0] != 'str':
        return None
    msg = call[2][0][1]
    return 'assert_unreached: %sReached unreachable code' % (msg + ' ' if msg else '')


# ---- the page ------------------------------------------------------------------------------------------------------------------------

class PageScan(html.parser.HTMLParser):
    """The scripts of a page in document order, and what the markup says that the evaluator needs: its element ids, the stylesheets it links, whether it is in quirks mode."""

    def __init__(self):
        html.parser.HTMLParser.__init__(self, convert_charrefs=False)
        self.scripts = []        # (attrs dict, text, ids_after)
        self.ids = []            # all ids, in order
        self.id_positions = []   # (id, element ordinal)
        self.elements = 0
        self.script_marks = []   # element ordinal when each script starts
        self.cur = None
        self.helpers = []
        self.links = []
        self.doctype = False
        self.in_script = False
        self.templates = 0       # templates that are not declarative shadow roots: their content is not the document's
        self.template_ids = []   # the ids of those that are in the document itself, with the ordinal of their element
        self.template_inner_ids = 0   # elements with an id inside a template's content (a clone of the content gives the document that many elements with the id)
        self.empty_id_positions = []  # (id, element ordinal) of the elements with an id that have nothing in them: the end tag follows the start tag, with white space or comments between
        self.open_empty = None        # (tag, id, ordinal) of the element whose start tag was the last thing the parser saw
        self.template_depth = 0  # inside a template (the ids of its content are not the document's)
        self.odd = []
        self.script_ends = []    # the offset just after each script's end tag (inline or not), in document order
        self.script_spans = []   # (start, end) of each script's text, in characters
        self.text_start = 0
        self.text = ''
        self.line_starts = [0]
        self.title = None        # the data of the first text node of the first <title>, as testharness.js reads it
        self.in_title = False
        self.title_buf = []
        self.doc_elements = []   # (element ordinal, tag, attrs dict) of the elements of the document's own tree, in tree order: not those of a template's content (a declarative root's included)

    def handle_decl(self, decl):
        if decl.lower().startswith('doctype'):
            self.doctype = True

    def handle_starttag(self, tag, attrs):
        a = dict(attrs)
        if tag == 'script':
            self.script_marks.append(self.elements)
            self.cur = (a, [])
            self.in_script = True
            line, col = self.getpos()
            gt = self.text.find('>', self.line_starts[line - 1] + col)
            self.text_start = gt + 1 if gt >= 0 else len(self.text)
            return
        if tag == 'title' and self.title is None:
            self.in_title = True
            self.title_buf = []
        self.elements += 1
        declarative = tag == 'template' and (a.get('shadowrootmode') or '').lower() in ('open', 'closed')
        if not declarative and not self.template_depth:
            self.doc_elements.append((self.elements, tag, a))
        if tag == 'template':
            self.template_depth += 1
            if not declarative:
                self.templates += 1
        # the id of an element in a template's content is not the document's, and a declarative template is not in the tree at all
        if 'id' in a and a['id'] is not None and not (self.template_depth and (tag != 'template' or declarative or self.template_depth > 1)):
            self.ids.append(a['id'])
            self.id_positions.append((a['id'], self.elements))
            if tag == 'template' and not declarative:
                self.template_ids.append((a['id'], self.elements))
        elif 'id' in a and a['id'] is not None and self.template_depth:
            self.template_inner_ids += 1
        self.open_empty = (tag, a['id'], self.elements) if 'id' in a and a['id'] is not None and not self.template_depth and tag not in ('template', 'script') else None
        if tag == 'link' and (a.get('rel') or '').lower() == 'stylesheet':
            self.links.append(a.get('href'))
        if tag in ('iframe', 'object', 'embed', 'svg', 'math'):
            self.odd.append(tag)

    def handle_entityref(self, name):
        self.open_empty = None
        if self.in_title:
            self.title_buf.append('&%s;' % name)

    def handle_charref(self, name):
        self.open_empty = None
        if self.in_title:
            self.title_buf.append('&#%s;' % name)

    def handle_endtag(self, tag):
        if self.open_empty is not None and self.open_empty[0] == tag:
            self.empty_id_positions.append((self.open_empty[1], self.open_empty[2]))
        self.open_empty = None
        if tag == 'template' and self.template_depth:
            self.template_depth -= 1
        if tag == 'title' and self.in_title:
            self.in_title = False
            self.title = html.unescape(''.join(self.title_buf))
        if tag == 'script' and self.in_script:
            self.scripts.append((self.cur[0], ''.join(self.cur[1]), self.script_marks[-1]))
            self.in_script = False
            line, col = self.getpos()
            at = self.line_starts[line - 1] + col
            gt = self.text.find('>', at)
            self.script_ends.append(gt + 1 if gt >= 0 else len(self.text))
            self.script_spans.append((self.text_start, at))   # the characters of the script's text, between its start tag and its end tag

    def handle_comment(self, data):
        pass   # a comment is no child that could hold a template: `open_empty` stays

    def handle_data(self, data):
        if data.strip():
            self.open_empty = None
        if self.in_script:
            self.cur[1].append(data)
        if self.in_title:
            self.title_buf.append(data)

    def unknown_decl(self, data):
        pass


CALL_SITE = re.compile(r'(?<![\w.$])(?:test|promise_test|async_test)\s*\(')
HARNESS_SRC = ('testharness.js', 'testharnessreport.js')


# The helper scripts of the pinned pages that the evaluator runs as part of the page, by base name: their source is read from the pin next to the page, and what a helper function does that the
# evaluator cannot fold (a loop on a read, a try with a finally) is a native of MODELED_HELPER_NATIVES, which the helper's own declaration does not replace.
MODELED_HELPER_FILES = ('css/css-typed-om/resources/testhelper.js', 'css/css-typed-om/the-stylepropertymap/properties/resources/testsuite.js', 'css/css-mixins/resources/utils.js', 'css/mediaqueries/resources/matchmedia-utils.js', 'css/support/interpolation-testcommon.js', 'css/css-transitions/support/helper.js', 'css/css-animations/support/testcommon.js', 'web-animations/testcommon.js')
# Where the evaluator reads a helper differently from the browsers, and why: interpolation-testcommon.js makes an `<a>` at load (`var anchor = document.createElement('a')`) that only `sanitizeUrls` uses, to
# resolve the addresses of url() values, which the evaluator does not model (sanitizeUrls is native, and refuses a value that has one); a node made at load would leave the markup stale for every later script.
# testhelper.js (css-typed-om) makes the rule of a declared StylePropertyMap with `cssRules[insertRule(...)]`: `insertRule(rule)` at its default index 0 returns 0, so the page's index is 0, which the evaluator does not know
# (the call gives a register); the rule is the first of the sheet it has just made.
HELPER_SOURCE_EDITS = {'interpolation-testcommon.js': (("var anchor = document.createElement('a');", "var anchor = null;"),),
                       'testhelper.js': (("const rule = style.sheet.cssRules[style.sheet.insertRule('#test { ' + cssText + '}')];", "style.sheet.insertRule('#test { ' + cssText + '}');\n  const rule = style.sheet.cssRules[0];"),)}
MODELED_HELPERS = tuple(os.path.basename(f) for f in MODELED_HELPER_FILES)


def reads_timing(wpt, rel, text, helpers):
    """Whether a page that waits (promise_test, a frame, a timer, an event) is one the evaluator reads: the page loads the helper of the transition pages (css/css-transitions/support/helper.js,
    whose `waitForFrame`, `addDiv` and event assertions the page's tests are written with), or the interpolation harness (css/support/interpolation-testcommon.js, whose `animate()` and transitions the pages use without a frame). A page that waits in another way stays with the reason it has; this is the set the event loop of Loop
    was built for, and it grows with the model (each page added is recorded in the browsers and replayed there)."""
    return any((helper_path(wpt, rel, h) or '').endswith(('css-transitions/support/helper.js', 'css-animations/support/testcommon.js', 'web-animations/testcommon.js', 'css/support/interpolation-testcommon.js')) for h in helpers if wpt is not None)


def is_modeled_helper(wpt, rel, src):
    """Whether ``src``, as the page ``rel`` loads it, is one of the helper files the evaluator runs (a base name is not enough: another `helper.js` is another script)."""
    return wpt is not None and helper_path(wpt, rel, src) is not None


LAST_UNREAD = None


def unread(why):
    """Why the last page was not read (for the people who run the evaluator by hand): evaluate_page returns None."""
    global LAST_UNREAD
    LAST_UNREAD = why
    return None


def helper_path(wpt, rel, src):
    """Where the pin has the helper a page loads as ``src``: next to the page for a relative address (`resources/matchmedia-utils.js`), under the pin's root for a root-relative one
    (`/css/mediaqueries/resources/matchmedia-utils.js`); None when that is not the file the evaluator models (the same base name from another directory is another script)."""
    src = src.split('?')[0]
    path = os.path.normpath(os.path.join(wpt, src.lstrip('/')) if src.startswith('/') else os.path.join(wpt, os.path.dirname(rel), src))
    return path if any(path == os.path.normpath(os.path.join(wpt, f)) for f in MODELED_HELPER_FILES) and os.path.exists(path) else None


def evaluate_page(rel, text, wpt=None, reveals=None):
    """The PageResult for an HTML page, or None when the page cannot be read as a whole (see the module comment). ``wpt`` is the pin's root, where the modeled helpers are read from."""
    global LAST_UNREAD
    LAST_UNREAD = None
    scan = PageScan()
    try:
        scan.text = text
        for m in re.finditer('\n', text):
            scan.line_starts.append(m.end())
        scan.feed(text)
        scan.close()
    except Exception:
        return unread('markup-parse')
    srcs = [a.get('src') for a, _, _ in scan.scripts if a.get('src')]
    # `scripts` holds the inline ones in `scan.scripts`; src scripts show as empty text with a src attribute
    inline = [(a, t, mark) for a, t, mark in scan.scripts if not a.get('src')]
    for a, t, mark in scan.scripts:
        if a.get('src') and wpt and not os.path.exists(os.path.normpath(os.path.join(wpt, a['src'].split('?')[0].lstrip('/')) if a['src'].startswith('/') else os.path.join(wpt, os.path.dirname(rel), a['src'].split('?')[0]))):
            continue   # a script the pin does not have is a 404 in the browsers too (css-typed-om pages still link a `comparisons.js` that was merged into testhelper.js): nothing of it is defined
        if a.get('src') and os.path.basename(a['src'].split('?')[0]) not in ('testharness.js', 'testharnessreport.js') + MODELED_HELPERS:
            return unread('helper-script:' + a['src'])
        if a.get('src') and os.path.basename(a['src'].split('?')[0]) in MODELED_HELPERS and not is_modeled_helper(wpt, rel, a['src']):
            return unread('helper-script:' + a['src'])
        if a.get('type') and a['type'].lower() not in ('text/javascript', 'application/javascript', 'text/ecmascript', ''):
            return unread('script-type')
    if scan.links or scan.odd:
        return unread('links-templates-or-frames:%s' % ', '.join(str(x) for x in (scan.links[:1] or scan.odd[:1])))
    res = PageResult()
    res.html = text
    res.ids = scan.ids
    res.quirks = not scan.doctype
    res.static_calls = sum(len(CALL_SITE.findall(t)) for _, t, _ in inline)
    it = Interp([])
    it.template_inner_ids = scan.template_inner_ids
    it.interpolation_page = any(os.path.basename((a.get('src') or '').split('?')[0]) == 'interpolation-testcommon.js' for a, _, _ in scan.scripts)
    it.shadow_page = 'shadowroot' in text.lower()
    it.reveals = reveals if reveals is not None else load_reveals().get(rel, {})
    it.title = scan.title if scan.title else os.path.basename(rel).split('.')[0]   # testharness.js get_title(): the title's first text node, else the file's name up to its first dot
    for (attrs, source, mark), end in [(sc, e) for sc, e in zip(scan.scripts, scan.script_ends) if not sc[0].get('src') or os.path.basename(sc[0]['src'].split('?')[0]) in MODELED_HELPERS]:
        from_helper = bool(attrs.get('src'))
        if attrs.get('src'):
            try:
                source = open(helper_path(wpt, rel, attrs['src']), encoding='utf-8').read()
            except (OSError, TypeError):
                return unread('helper-read')
            for old, new in HELPER_SOURCE_EDITS.get(os.path.basename(attrs['src'].split('?')[0]), ()):
                if old not in source:
                    return unread('helper-edit-stale')   # the pin moved: the edit no longer finds its text
                source = source.replace(old, new)
            attrs = {}
        it.enter_script(len(text[:end].encode('utf-8', 'surrogatepass')), [i for i, pos in scan.id_positions if pos <= mark], [i for i, pos in scan.template_ids if pos <= mark], [i for i, pos in scan.empty_id_positions if pos <= mark], [(t, a) for o, t, a in scan.doc_elements if o <= mark])
        try:
            prog = J.parse_program(source)
        except Exception:
            return unread('script-parse')
        scope = it.glob
        try:
            it.in_helper = from_helper
            it.hoist(prog, scope)
            if from_helper:
                it.override_helpers(scope)
            for st in prog:
                it.exec(st, scope)
            it.in_helper = False
            if from_helper:
                it.override_helpers(scope)
            if it.loop.outstanding():
                return unread('top-level:wait-pending')   # a callback or job the script started would run after it
            if it.queued and any(e2 > end for (a2, _, _), e2 in zip(scan.scripts, scan.script_ends) if not a2.get('src')):
                return unread('top-level:promise-test-before-later-script')   # a test that waits would be running while the next script runs
            it.run_queued()
        except JSThrow:
            if from_helper:
                return unread('top-level:JSThrow')
            # an exception no one catches ends that script and no more: the statements after it do not run, the tests it had made stand (the harness reports the error beside them), and the
            # scripts after it run (a page of the properties/ battery whose `syntax` the helper does not know throws after its first tests)
            it.in_helper = False
            if it.loop.outstanding():
                return unread('top-level:wait-pending')
            it.run_queued()
        except (Unmodeled, BreakSignal, ContinueSignal, ReturnSignal, RecursionError) as e:
            return unread('top-level:%s' % (getattr(e, 'construct', None) or type(e).__name__))   # a top-level statement the evaluator cannot run: the set of tests is not known
    stale = [key for key, entries in it.reveals.items() if it.revealed.get(key, 0) != len(entries)]
    if stale:
        sys.exit('CSS_CSSOM_SCRIPT_REVEALS: %s test %s: %d of %d lines used (a line the page does not ask for is a line to remove)' % (rel, stale[0], it.revealed.get(stale[0], 0), len(it.reveals[stale[0]])))
    res.ops = it.ops
    res.tests = it.tests
    return res


# ---- the flat program ----------------------------------------------------------------------------------------------------------------------

def esc_field(s):
    return s.replace('\\', '\\\\').replace('\t', '\\t').replace('\n', '\\n').replace('\r', '\\r').replace('\0', '\\0')


def render_program(rel, res):
    """The text of a PageResult for the runner: ``P file quirks tests``, ``H html``, then the ops. The tests the evaluator could not model have no ops (their numbers are in the page's
    list); the runner reports a result for each test that has ops."""
    modeled = sum(1 for t in res.tests if t.reason is None)
    lines = ['P\t%s\t%d\t%d' % (esc_field(rel), 1 if res.quirks else 0, modeled), 'H\t' + esc_field(res.html)]
    for op in res.ops:
        lines.append('O\t' + '\t'.join(esc_field(f) for f in op))
    return ('\n'.join(lines) + '\n').encode('utf-8', 'surrogatepass')


# ---- the reasons ---------------------------------------------------------------------------------------------------------------------------

GEOMETRY = re.compile(r'offset(?:Width|Height|Left|Top|Parent)|client(?:Width|Height|Left|Top)|scroll(?:Width|Height|Top|Left)|getBoundingClientRect|getClientRects|focus|hover', re.I)


# What needs the Web Animations model (an Animation object, an effect, the animations of an element or a document, the events of CSS animations): the reserved code of REASON_CODES, so that the
# work that waits for the model is a count and not a part of the other reasons.
ANIMATION_MODEL = re.compile(r'getAnimations|animate\b|Animation(?!Frame)|KeyframeEffect|CSSTransition|CSSAnimation|timeline|playState|animation-event|getComputedTiming|getKeyframes|setKeyframes|commitStyles|'
                             r'-effect$|dom-element-effect|\.effect', re.I)


def reason_code(construct):
    """The code of REASON_CODES for a test the evaluator could not turn into ops: a residue code where the construct is one of those (geometry), else ``unmodeled:<construct>``."""
    if construct == 'unpinned-draft':
        return 'unpinned-draft'
    if construct == 'shared-state':
        return 'unmodeled:shared-state'
    if construct == 'script-before-markup-end':
        return 'unmodeled:incremental-document'
    if GEOMETRY.search(construct) or construct.startswith('layout-'):
        return 'layout-geometry'
    if ANIMATION_MODEL.search(construct):
        return 'animation-model'
    return 'unmodeled:' + construct
