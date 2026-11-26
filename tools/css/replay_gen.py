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
"""The replay of a flat program on the real DOM of a browser: the independent reading of the evaluator.

    replay_gen.py PROGRAMS_TSV PAGE_ROOT OUT_ROOT [--pages FILE] [--plant PAGE=NAME ...]

The flat program of a page (``script.tsv``, tools/css/cssom_eval.py) is what the library's runner executes. The page itself is what a browser executes. This file is the third thing: it
reads the *program* (not the evaluator, not the page's script) and writes, for each page, the page's own markup with the text of every inline script replaced by the JavaScript that
performs the program's ops on the browser's DOM in the same place, under the page's own testharness.js. The replay is run in Chromium and Firefox (tools/oracle/css_page_record.py
--replay) and what each test of it reports has to be what the page reports for the same test: when it is not, the evaluator turned the page into a program that is not the page
(a loop unrolled one short, an assertion taken as another, a function inlined with the wrong scope) and no number the program yields can be trusted. Nothing here uses the library.

The tests of the replay are named ``<index>|<name>`` (the index of the test in the page, so the replay's tests are matched to the page's whatever their names); a test the evaluator did
not turn into ops has no replay. ``doc N`` ops (the runner parses the markup up to N) are not translated: the browser has the document the page's script saw, because the script is where it
was. ``--plant PAGE=NAME`` mistranslates one page on purpose (``drop-assert``, ``flip-expect``, ``wrong-id``, ``negate-cmp``) for the controls of the oracle.
"""
import hashlib
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

UNESC = {'t': '\t', 'n': '\n', 'r': '\r', '0': '\0', '\\': '\\'}


def unesc(s):
    return re.sub(r'\\(.)', lambda m: UNESC.get(m.group(1), m.group(1)), s, flags=re.S)


def split_programs(data):
    """{page: (sha-256 of the program's bytes, html, [op fields])} for the text of script.tsv."""
    out = {}
    cur = None
    for raw in data.split(b'\n'):
        if not raw:
            continue
        line = raw.decode('utf-8', 'surrogatepass')
        f = line.split('\t')
        if f[0] == 'P':
            cur = [unesc(f[1]), hashlib.sha256(), None, []]
            out[cur[0]] = cur
        if cur is None:
            continue
        cur[1].update(raw + b'\n')
        if f[0] == 'H':
            cur[2] = unesc(f[1])
        elif f[0] == 'O':
            cur[3].append([unesc(x) for x in f[1:]])
    return {k: (v[1].hexdigest(), v[2], v[3]) for k, v in out.items()}


def jstr(s):
    """A JavaScript string literal safe inside an HTML or XML script element."""
    return json.dumps(s, ensure_ascii=True).replace('<', '\\u003c').replace('>', '\\u003e').replace('&', '\\u0026')


def lit(f):
    kind, _, v = f.partition(':')
    if kind == 's':
        return jstr(v)
    if kind == 'n':
        return v
    if kind == 'b':
        return v
    if kind == 'N':
        return 'null'
    if kind == 'u':
        return 'undefined'
    if kind == 'r':
        return 'R.r[%s]' % jstr(v)
    if kind == 'e':
        return 'R.e[%s]' % jstr(v)
    if kind in ('o', 'a', 'f'):   # an object, an Animation or an effect (`R.o` holds them: an animation is the object getAnimations() gave, an effect the one the page made or read)
        return 'R.o[%s]' % jstr(v)
    raise ValueError('operand %r' % f)


def E(name):
    return 'R.e[%s]' % jstr(name)


def S(name):
    return 'R.s[%s]' % jstr(name)


def Rg(name):
    return 'R.r[%s]' % jstr(name)


def O(name):
    return 'R.o[%s]' % jstr(name)


def idx_arg(f):
    """An index argument of an op (`n:3`, or `u:` for none) as the argument of the call."""
    if f.startswith('r:'):   # a number the program read (`sheet.cssRules.length`)
        return Rg(f[2:])
    return '' if f.startswith('u:') else f[2:]


def event_field(ev, field):
    """The member of a transition or animation event that a register of the program reads: the name an animation event has is its `animationName`, which the program reads as the `propertyName` of a transition's."""
    if field == 'propertyName':
        return '(%s.propertyName !== undefined ? %s.propertyName : %s.animationName)' % (ev, ev, ev)
    return '%s.%s' % (ev, field)


def js_num(x):
    """A number of the JSON the evaluator writes (Infinity and NaN are bare words) as a JavaScript literal."""
    if isinstance(x, float) and x != x:
        return 'NaN'
    if x in (float('inf'), float('-inf')):
        return 'Infinity' if x > 0 else '-Infinity'
    return json.dumps(x)


def js_value(v):
    if isinstance(v, str):
        return jstr(v)
    if v is None:
        return 'null'
    if isinstance(v, bool):
        return 'true' if v else 'false'
    if isinstance(v, (int, float)):
        return js_num(v)
    if isinstance(v, list):
        return '[' + ', '.join(js_value(x) for x in v) + ']'
    if isinstance(v, dict) and set(v) == {'s'}:
        return jstr(v['s'])   # the offset of a keyframe the page gave as a string (a DOMString of the IDL union)
    raise ValueError('value %r' % (v,))


def kf_js(text):
    """The `keyframes` argument of an op, as the JavaScript the page wrote it (the values are the strings the conversion of the IDL makes of them)."""
    v = json.loads(text, parse_constant=lambda c: float(c.replace('Infinity', 'inf').replace('NaN', 'nan')))
    if v['k'] == 'null':
        return 'null'
    if v['k'] == 'array':
        out = []
        for f in v['frames']:
            if f is None:
                out.append('null')
                continue
            members = []
            if 'offset' in f:
                members.append('offset: ' + js_value(f['offset']))
            if 'easing' in f:
                members.append('easing: ' + js_value(f['easing']))
            if 'composite' in f:
                members.append('composite: ' + js_value(f['composite']))
            members += ['[%s]: %s' % (jstr(n), js_value(x)) for n, x in f['props']]
            out.append('{' + ', '.join(members) + '}')
        return '[' + ', '.join(out) + ']'
    members = []
    for k in ('offset', 'easing', 'composite'):
        if v[k]:
            members.append('%s: %s' % (k, js_value(v[k])))
    members += ['[%s]: %s' % (jstr(n), js_value(x)) for n, x in v['props']]
    return '{' + ', '.join(members) + '}'


def timing_js(t):
    return '{' + ', '.join('%s: %s' % (k, js_value(x)) for k, x in t.items()) + '}'


def options_js(text):
    v = json.loads(text, parse_constant=lambda c: float(c.replace('Infinity', 'inf').replace('NaN', 'nan')))
    members = [(k, x) for k, x in v['timing'].items()]
    for k in ('composite', 'iterationComposite', 'pseudoElement'):
        if k in v:
            members.append((k, v[k]))
    return '{' + ', '.join('%s: %s' % (k, js_value(x)) for k, x in members) + '}'


HSTACK = []   # the blocks of a listener's body that are open: ('hl', id, event registers) for the listener, ('hraf', None, None) for a requestAnimationFrame callback made inside it


def event_regs(regs, ev, etype):
    """The statements that put the fields of the event `ev` in the registers of a listener's block (type, propertyName or animationName, elapsedTime, pseudoElement)."""
    fields = ('type', 'propertyName', 'elapsedTime', 'pseudoElement')
    return ' '.join('%s = %s;' % (Rg(r), event_field(ev, f)) for r, f in zip(regs, fields))


# Typed OM (css-typed-om-1): the Y ops of tools/conformance/css_cssom_script_suite.c are the page's own calls on the browser's objects (`new CSSUnitValue(1, 'px')`, `CSS.px(1)`, `x.add(y)`, `map.get('width')`), and
# the assertions are the helper file's own functions (css/css-typed-om/resources/testhelper.js, which the replay page keeps loaded).
YOPS = {'ynew', 'yst', 'ycall', 'yget', 'yset', 'yidx', 'yidxset', 'yiter', 'yarr', 'yobj', 'ymap', 'yinst', 'yclass', 'yassert_sv_eq', 'yassert_sv_arr', 'yassert_sv_unordered', 'yassert_nt', 'yassert_matrix',
        'yassert_channel'}
TRY_REGS = []   # the registers of the open `try R` ops, innermost last
MAP_SOURCE = {}   # the style declaration variable -> the JavaScript expression of the map it stands for, set by the op that made the declaration


def translate_typed(n, a):
    if n == 'ynew':
        return '%s = new %s(%s);' % (Rg(a[0]), a[1], ', '.join(lit(x) for x in a[2:]))
    if n == 'yst':
        return '%s = %s.%s(%s);' % (Rg(a[0]), a[1], a[2], ', '.join(lit(x) for x in a[3:]))
    if n == 'ycall':
        return '%s = %s.%s(%s);' % (Rg(a[0]), lit(a[1]), a[2], ', '.join(lit(x) for x in a[3:]))
    if n == 'yget':
        return '%s = %s[%s];' % (Rg(a[0]), lit(a[1]), jstr(a[2]))
    if n == 'yset':
        return '%s[%s] = %s;' % (lit(a[0]), jstr(a[1]), lit(a[2]))
    if n == 'yidx':
        return '%s = %s[%s];' % (Rg(a[0]), lit(a[1]), a[2])
    if n == 'yidxset':
        return '%s[%s] = %s;' % (lit(a[0]), a[1], lit(a[2]))
    if n == 'yiter':
        return '%s = [...%s];' % (Rg(a[0]), lit(a[1]))
    if n == 'yarr':
        return '%s = [%s];' % (Rg(a[0]), ', '.join(lit(x) for x in a[1:]))
    if n == 'yobj':
        return '%s = {%s};' % (Rg(a[0]), ', '.join('%s: %s' % (jstr(a[i]), lit(a[i + 1])) for i in range(1, len(a) - 1, 2)))
    if n == 'ymap':
        return '%s = %s;' % (Rg(a[0]), MAP_SOURCE[a[1]])
    if n == 'yinst':
        return '%s = (%s instanceof %s);' % (Rg(a[0]), lit(a[1]), a[2])
    if n == 'yclass':
        if len(a) > 2 and a[2] == 'tag':
            return '%s = Object.prototype.toString.call(%s).slice(8, -1);' % (Rg(a[0]), lit(a[1]))
        return '%s = %s.constructor.name;' % (Rg(a[0]), lit(a[1]))
    fn = {'yassert_sv_eq': 'assert_style_value_equals', 'yassert_sv_arr': 'assert_style_value_array_equals', 'yassert_sv_unordered': 'assert_style_value_array_unordered_equals',
          'yassert_nt': 'assert_numeric_type_equals', 'yassert_matrix': 'assert_matrix_approx_equals', 'yassert_channel': 'assert_color_channel_approx_equals'}[n]
    extra = ', 1e-6' if n == 'yassert_matrix' else ''
    if n == 'yassert_sv_eq' and len(a) > 2:
        extra = ', ' + lit(a[2])   # the page's tolerance
    return '%s(%s, %s%s);' % (fn, lit(a[0]), lit(a[1]), extra)


def translate(op):
    """The JavaScript statement of one op (a list of fields, the op name first)."""
    n, a = op[0], op[1:]
    if n in YOPS:
        return translate_typed(n, a)
    if n == 'hl':
        # a listener with a body: the function of the listener is written open, the ops of the block are its statements, and `hend` closes it and adds it
        HSTACK.append(('hl', a[0], a[3:7]))
        return 'R.f[%s] = {el: %s, type: %s, fn: t.step_func(function (ev) { %s' % (jstr(a[0]), E(a[1]), jstr(a[2]), event_regs(a[3:7], 'ev', a[2]))
    if n == 'hraf':
        regs = next(e for e in reversed(HSTACK) if e[0] == 'hl')[2]
        HSTACK.append(('hraf', None, None))
        return '(function (ev) { requestAnimationFrame(t.step_func(function () { %s' % event_regs(regs, 'ev', '')
    if n == 'hend':
        kind, ident, regs = HSTACK.pop()
        if kind == 'hraf':
            return '})); })(ev);'
        return '})}; R.f[%s].el.addEventListener(R.f[%s].type, R.f[%s].fn);' % (jstr(ident), jstr(ident), jstr(ident))
    if n == 'aeach':
        return 'R.l[%s].forEach(function (a) { R.o[%s] = a;' % (jstr(a[1]), jstr(a[0]))
    if n == 'aend':
        return '});'
    if n == 'hpush':
        return 'R.c[%s].push(%s);' % (jstr(a[0]), lit(a[1]))
    if n == 'hfail':
        return 'assert_unreached(%s);' % jstr(a[0])
    if n == 'hrm':
        return 'R.f[%s].el.removeEventListener(R.f[%s].type, R.f[%s].fn);' % (jstr(a[0]), jstr(a[0]), jstr(a[0]))
    if n == 'elem':
        r, how = a[0], a[1]
        if how == 'byid':
            return '%s = document.getElementById(%s);' % (E(r), jstr(a[2]))
        if how in ('body', 'head'):
            return '%s = document.%s;' % (E(r), how)
        if how == 'html':
            return '%s = document.documentElement;' % E(r)
        if how == 'or':
            return '%s = %s || %s;' % (E(r), E(a[2]), E(a[3]))
        root = 'document' if a[2] == 'doc' else E(a[2])
        if how == 'sel':
            return '%s = %s.querySelector(%s);' % (E(r), root, jstr(a[3]))
        if how == 'list':
            return '%s = R.l[%s][%s] || null;' % (E(r), jstr(a[2]), a[3])
        if how == 'qsa':
            return '%s = %s.querySelectorAll(%s)[%s] || null;' % (E(r), root, jstr(a[3]), a[4] if len(a) > 4 else '0')
        if how == 'nav':
            return '%s = %s.%s;' % (E(r), E(a[2]), 'content' if a[3] == 'templateContent' else a[3])
        if how == 'byidin':
            return '%s = %s.getElementById(%s);' % (E(r), E(a[2]), jstr(a[3]))
        if how == 'ftarget':
            # css-mixins/resources/utils.js find_target([e]), as the helper writes it (the runner walks the tree itself)
            return ('%s = (function find_target(elements) { for (let e of (elements ?? [])) { let t = e.id == "target" ? e : null; t ??= find_target(e.children); t ??= find_target(e.shadowRoot?.children); '
                    'if (t) { return t; } } return null; })([%s]);') % (E(r), E(a[2]))
    if n == 'gcs':
        MAP_SOURCE[a[0]] = '%s.computedStyleMap()' % E(a[1])
        # with no pseudo-element the call has one argument: both browsers answer a root's rlh differently when an explicit undefined is passed
        return '%s = getComputedStyle(%s%s);' % (S(a[0]), E(a[1]), '' if a[2] == '' else ', ' + jstr(a[2]))
    if n == 'style':
        MAP_SOURCE[a[0]] = '%s.attributeStyleMap' % E(a[1])
        return '%s = %s.style;' % (S(a[0]), E(a[1]))
    if n == 'sget':
        return '%s = %s.getPropertyValue(%s);' % (Rg(a[0]), S(a[1]), jstr(a[2]))
    if n == 'sattr':
        return '%s = %s[%s];' % (Rg(a[0]), S(a[1]), jstr(a[2]))
    if n == 'shas':
        return '%s = (%s in %s);' % (Rg(a[0]), jstr(a[2]), S(a[1]))
    if n == 'sprio':
        return '%s = %s.getPropertyPriority(%s);' % (Rg(a[0]), S(a[1]), jstr(a[2]))
    if n == 'sitem':
        return '%s = %s.item(%s);' % (Rg(a[0]), S(a[1]), Rg(a[2][2:]) if a[2].startswith('r:') else a[2])
    if n == 'slen':
        return '%s = %s.length;' % (Rg(a[0]), S(a[1]))
    if n == 'scss':
        return '%s = %s.cssText;' % (Rg(a[0]), S(a[1]))
    if n == 'sset':
        return '%s.setProperty(%s, %s, %s);' % (S(a[0]), jstr(a[1]), jstr(a[2]), jstr(a[3]))
    if n == 'ssetv':   # the value is a register: ToString of it, and null is the empty string ([LegacyNullToEmptyString])
        return '%s.setProperty(%s, (function (v) { return v === null ? "" : String(v); })(%s), %s);' % (S(a[0]), jstr(a[1]), lit(a[2]), jstr(a[3]))
    if n == 'scat':   # String() of each part is ToString (a template literal writes `${null}` as "null", which a join would not)
        return '%s = %s;' % (Rg(a[0]), ' + '.join('String(%s)' % lit(x) for x in a[1:]))
    if n == 'isnan':
        return '%s = isNaN(%s);' % (Rg(a[0]), lit(a[1]))
    if n == 'sattrset':
        return '%s[%s] = %s;' % (S(a[0]), jstr(a[1]), jstr(a[2]))
    if n == 'sattrsetv':
        return '%s[%s] = %s;' % (S(a[0]), jstr(a[1]), lit(a[2]))
    if n == 'scsstextv':
        return '%s.cssText = %s;' % (S(a[0]), lit(a[1]))
    if n == 'scsstext':
        return '%s.cssText = %s;' % (S(a[0]), jstr(a[1]))
    if n == 'sremove':
        return '%s = %s.removeProperty(%s);' % (Rg(a[0]), S(a[1]), jstr(a[2]))
    if n == 'setattr':
        return '%s.setAttribute(%s, %s);' % (E(a[0]), jstr(a[1]), jstr(a[2]))
    if n == 'getattr':
        return '%s = %s.getAttribute(%s);' % (Rg(a[0]), E(a[1]), jstr(a[2]))
    if n == 'hasattr':
        return '%s = %s.hasAttribute(%s);' % (Rg(a[0]), E(a[1]), jstr(a[2]))
    if n == 'rmattr':
        return '%s.removeAttribute(%s);' % (E(a[0]), jstr(a[1]))
    if n in ('classadd', 'classremove'):
        return '%s.classList.%s(%s);' % (E(a[0]), n[5:], ', '.join(jstr(x) for x in a[1:]))
    if n == 'classtoggle':
        return '%s = %s.classList.toggle(%s);' % (Rg(a[0]), E(a[1]), jstr(a[2]))
    if n == 'classhas':
        return '%s = %s.classList.contains(%s);' % (Rg(a[0]), E(a[1]), jstr(a[2]))
    if n == 'create':
        if a[2]:
            return '%s = document.createElementNS(%s, %s);' % (E(a[0]), jstr(a[2]), jstr(a[1]))
        return '%s = document.createElement(%s);' % (E(a[0]), jstr(a[1]))
    if n == 'ctext':
        return '%s = document.createTextNode(%s);' % (E(a[0]), jstr(a[1]))
    if n == 'ccomment':
        return '%s = document.createComment(%s);' % (E(a[0]), jstr(a[1]))
    if n == 'cfrag':
        return '%s = document.createDocumentFragment();' % E(a[0])
    if n == 'clone':
        return '%s = %s.cloneNode(%s);' % (E(a[0]), E(a[1]), a[2])
    if n in ('append', 'prepend', 'replacechildren', 'before', 'after', 'replacewith'):
        method = {'replacechildren': 'replaceChildren', 'replacewith': 'replaceWith'}.get(n, n)
        return '%s.%s(%s);' % (E(a[0]), method, ', '.join(lit(x) for x in a[1:]))
    if n == 'appendchild':
        return '%s.appendChild(%s);' % (E(a[0]), E(a[1]))
    if n == 'insertbefore':
        return '%s.insertBefore(%s, %s);' % (E(a[0]), E(a[1]), lit(a[2]))
    if n == 'removechild':
        return '%s.removeChild(%s);' % (E(a[0]), E(a[1]))
    if n == 'replacechild':
        return '%s.replaceChild(%s, %s);' % (E(a[0]), E(a[1]), E(a[2]))
    if n == 'remove':
        return '%s.remove();' % E(a[0])
    if n == 'tcget':
        return '%s = %s.textContent;' % (Rg(a[0]), E(a[1]))
    if n == 'tcset':
        return '%s.textContent = %s;' % (E(a[0]), jstr(a[1]))
    if n == 'tcsetv':
        return '%s.textContent = %s;' % (E(a[0]), lit(a[1]))
    if n == 'dset':
        return '%s.data = %s;' % (E(a[0]), jstr(a[1]))
    if n == 'ihget':
        return '%s = %s.innerHTML;' % (Rg(a[0]), E(a[1]))
    if n == 'ohget':
        return '%s = %s.outerHTML;' % (Rg(a[0]), E(a[1]))
    if n == 'ihset':
        return '%s.innerHTML = %s;' % (E(a[0]), jstr(a[1]))
    if n == 'ihsetu':
        return '%s.setHTMLUnsafe(%s);' % (E(a[0]), jstr(a[1]))
    if n == 'attach':
        return '%s = %s.attachShadow({mode: %s});' % (E(a[0]), E(a[1]), jstr(a[2]))
    if n == 'rnsheets':
        return '%s = %s.styleSheets.length;' % (Rg(a[0]), E(a[1]))
    if n == 'rsheetat':
        return '%s = %s.styleSheets[%s];' % (O(a[0]), E(a[1]), a[2])
    if n == 'radoptset':
        return '%s.adoptedStyleSheets = [%s];' % (E(a[0]), ', '.join(O(x) for x in a[1:]))
    if n == 'radoptpush':
        return '%s.adoptedStyleSheets.push(%s);' % (E(a[0]), O(a[1]))
    if n == 'radoptn':
        return '%s = %s.adoptedStyleSheets.length;' % (Rg(a[0]), E(a[1]))
    if n == 'radoptat':
        return '%s = %s.adoptedStyleSheets[%s];' % (O(a[0]), E(a[1]), a[2])
    if n == 'nread':
        if a[2] == 'hasChildNodes':
            return '%s = %s.hasChildNodes();' % (Rg(a[0]), E(a[1]))
        return '%s = %s.%s;' % (Rg(a[0]), E(a[1]), a[2])
    if n == 'contains':
        return '%s = %s.contains(%s);' % (Rg(a[0]), E(a[1]), lit(a[2]))
    if n == 'matches':
        return '%s = %s.matches(%s);' % (Rg(a[0]), E(a[1]), jstr(a[2]))
    if n == 'closest':
        return '%s = %s.closest(%s);' % (E(a[0]), E(a[1]), jstr(a[2]))
    if n == 'child':
        return '%s = %s.%s[%s] || null;' % (E(a[0]), E(a[1]), 'children' if a[2] == 'elements' else 'childNodes', a[3])
    if n == 'nchildren':
        return '%s = %s.%s.length;' % (Rg(a[0]), E(a[1]), 'children' if a[2] == 'elements' else 'childNodes')
    if n == 'qsa':
        return 'R.l[%s] = %s.querySelectorAll(%s);' % (jstr(a[0]), 'document' if a[1] == 'doc' else E(a[1]), jstr(a[2]))
    if n == 'llen':
        return '%s = R.l[%s].length;' % (Rg(a[0]), jstr(a[1]))
    if n == 'qlen':
        return '%s = %s.querySelectorAll(%s).length;' % (Rg(a[0]), 'document' if a[1] == 'doc' else E(a[1]), jstr(a[2]))
    if n == 'ga':
        root = 'document' if a[1] == 'doc' else E(a[1])
        return 'R.l[%s] = %s.getAnimations(%s);' % (jstr(a[0]), root, '{subtree: true}' if a[3] == 'true' else '')
    if n == 'alen':
        return '%s = R.l[%s].length;' % (Rg(a[0]), jstr(a[1]))
    if n == 'aat':
        return 'R.o[%s] = R.l[%s][%s];' % (jstr(a[0]), jstr(a[1]), a[2])
    if n == 'aget':
        if a[2] == 'className':   # `Object.prototype.toString.call(animation)`, which is what assert_class_string compares
            return '%s = Object.prototype.toString.call(R.o[%s]).slice(8, -1);' % (Rg(a[0]), jstr(a[1]))
        return '%s = R.o[%s].%s;' % (Rg(a[0]), jstr(a[1]), a[2])
    if n == 'pgen':   # the promise the Animation has now (`ready` or `finished`): the object itself, so that two reads can be compared for identity and a wait is for this one
        return '%s = R.o[%s].%s;' % (Rg(a[0]), jstr(a[1]), a[2])
    if n == 'pwait':
        # pwait A which GEN EXPECT [REG]: the wait of the page for the promise it read (`await p`, `promise_rejects_dom`, or the try that expects a rejection)
        if a[3] == '':
            return 'await %s;' % lit(a[2])
        if a[3].startswith('dom:'):
            return 'await promise_rejects_dom(t, %s, %s);' % (jstr(a[3][4:]), lit(a[2]))
        return 'try { await %s; assert_unreached("the promise was fulfilled, and the test expected a rejection"); } catch (err) { %s = err.name; }' % (lit(a[2]), Rg(a[4]))
    if n == 'am':
        return 'R.o[%s].%s(%s);' % (jstr(a[0]), a[1], ', '.join(lit(x) for x in a[2:]))
    if n == 'asetv':
        return 'R.o[%s].%s = %s;' % (jstr(a[0]), a[1], lit(a[2]))
    if n == 'calc':
        return '%s = (%s %s %s);' % (Rg(a[0]), lit(a[2]), a[1], lit(a[3]))
    if n == 'pint':
        return '%s = parseInt(%s, 10);' % (Rg(a[0]), lit(a[1]))
    if n == 'pfloat':
        return '%s = parseFloat(%s);' % (Rg(a[0]), lit(a[1]))
    if n == 'aset':
        return 'R.o[%s].%s = %s;' % (jstr(a[0]), a[1], jstr(a[2]))
    if n == 'tget':
        if a[1].startswith('f'):   # an effect handle: `animation.effect` read, or a KeyframeEffect the page made
            return '%s = R.o[%s].%s().%s;' % (Rg(a[0]), jstr(a[1]), 'getTiming' if a[2] == 'timing' else 'getComputedTiming', a[3])
        return '%s = R.o[%s].effect.%s().%s;' % (Rg(a[0]), jstr(a[1]), 'getTiming' if a[2] == 'timing' else 'getComputedTiming', a[3])
    if n == 'anew':
        return 'R.o[%s] = %s.animate(%s, %s);' % (jstr(a[0]), E(a[1][2:]) if a[1].startswith('e:') else 'null', kf_js(a[2]), options_js(a[3]))
    if n == 'animnew':
        effect = lit(a[1])
        timeline = {'d': ', document.timeline', 'n': ', null', 'u': ''}[a[2]]
        return 'R.o[%s] = new Animation(%s%s);' % (jstr(a[0]), effect, timeline)
    if n == 'enew':
        return 'R.o[%s] = new KeyframeEffect(%s, %s, %s);' % (jstr(a[0]), lit(a[1]), kf_js(a[2]), options_js(a[3]))
    if n == 'ecopy':
        return 'R.o[%s] = new KeyframeEffect(%s);' % (jstr(a[0]), lit(a[1]))
    if n == 'aeff':
        return 'R.o[%s] = R.o[%s].effect;' % (jstr(a[0]), jstr(a[1]))
    if n == 'asettl':
        return 'R.o[%s].timeline = %s;' % (jstr(a[0]), 'null' if a[1] == 'n' else 'document.timeline')
    if n == 'aseteff':
        return 'R.o[%s].effect = %s;' % (jstr(a[0]), lit(a[1]))
    if n == 'eget':
        return '%s = R.o[%s].%s;' % (Rg(a[0]), jstr(a[1]), a[2])
    if n == 'eset':
        return 'R.o[%s].%s = %s;' % (jstr(a[0]), a[1], lit(a[2]))
    if n == 'etarget':
        return '%s = R.o[%s].target;' % (E(a[0]), jstr(a[1]))
    if n == 'esettarget':
        return 'R.o[%s].target = %s;' % (jstr(a[0]), lit(a[1]))
    if n == 'ekf':
        return 'R.l[%s] = R.o[%s].getKeyframes();' % (jstr(a[0]), jstr(a[1]))
    if n == 'kflen':
        return '%s = R.l[%s].length;' % (Rg(a[0]), jstr(a[1]))
    if n == 'kfget':
        return '%s = R.l[%s][%s][%s];' % (Rg(a[0]), jstr(a[1]), a[2], jstr(a[3]))
    if n == 'kfhas':
        return '%s = R.l[%s][%s].hasOwnProperty(%s);' % (Rg(a[0]), jstr(a[1]), a[2], jstr(a[3]))
    if n == 'kfcmp':
        want = json.loads(a[2])
        return 'assert_frames_equal(R.l[%s][%s], %s, %s);' % (jstr(a[0]), a[1], '{' + ', '.join('%s: %s' % (jstr(k), js_value(x)) for k, x in want.items()) + '}', jstr(a[3]))
    if n == 'esetkf':
        return 'R.o[%s].setKeyframes(%s);' % (jstr(a[0]), kf_js(a[1]))
    if n == 'eupdate':
        return 'R.o[%s].updateTiming(%s);' % (jstr(a[0]), timing_js(json.loads(a[1])['timing']))
    if n == 'iftrue':
        return 'if (%s) {' % lit(a[0])
    if n == 'iffalse':
        return 'if (!%s) {' % lit(a[0])
    if n == 'else':
        return '} else {'
    if n == 'endif':
        return '}'
    if n == 'sheetof':
        return '%s = %s.sheet;' % (O(a[0]), E(a[1]))
    if n == 'nsheets':
        return '%s = document.styleSheets.length;' % Rg(a[0])
    if n == 'sheetat':
        index = Rg(a[1][2:]) if a[1].startswith('r:') else a[1]
        return '%s = document.styleSheets%s;' % (O(a[0]), '[%s]' % index if a[2] == 'undefined' else '.item(%s)' % index)
    if n == 'newsheet':
        fields = []
        if a[1].startswith('s:'):
            fields.append('media: %s' % jstr(a[1][2:]))
        if a[2] == 'b:true':
            fields.append('disabled: true')
        return '%s = new CSSStyleSheet(%s);' % (O(a[0]), '{%s}' % ', '.join(fields) if fields else '')
    if n == 'replacesync':
        return '%s.replaceSync(%s);' % (O(a[0]), jstr(a[1]))
    if n == 'rlen':
        return '%s = %s.cssRules.length;' % (Rg(a[0]), O(a[1]))
    if n == 'ruleat':
        index = Rg(a[2][2:]) if a[2].startswith('r:') else a[2]
        return '%s = %s.cssRules%s;' % (O(a[0]), O(a[1]), '[%s]' % index if a[3] == 'undefined' else '.item(%s)' % index)
    if n == 'klen':
        return '%s = %s.length;' % (Rg(a[0]), O(a[1]))
    if n == 'kat':
        return '%s = %s[%s];' % (O(a[0]), O(a[1]), a[2])
    if n == 'rparent':
        return '%s = %s.parentRule;' % (O(a[0]), O(a[1]))
    if n == 'rsheet':
        return '%s = %s.parentStyleSheet;' % (O(a[0]), O(a[1]))
    if n == 'rstyle':
        MAP_SOURCE[a[0]] = '%s.styleMap' % O(a[1])
        return '%s = %s.style;' % (S(a[0]), O(a[1]))
    if n == 'omedia':
        return '%s = %s.media;' % (O(a[0]), O(a[1]))
    if n == 'kfind':
        return '%s = %s.findRule(%s);' % (O(a[0]), O(a[1]), jstr(a[2]))
    if n == 'ownernode':
        return '%s = %s.ownerNode;' % (E(a[0]), O(a[1]))
    if n == 'ownerrule':
        return '%s = %s.ownerRule;' % (O(a[0]), O(a[1]))
    if n == 'rattr':
        return '%s = %s[%s];' % (Rg(a[0]), O(a[1]), jstr(a[2]))
    if n == 'rtype':
        return '%s = %s.type;' % (Rg(a[0]), O(a[1]))
    if n == 'shattr':
        return '%s = %s[%s];' % (Rg(a[0]), O(a[1]), jstr(a[2]))
    if n == 'insertrule':
        return '%s = %s.insertRule(%s);' % (Rg(a[0]), O(a[1]), ', '.join([jstr(a[2])] + ([idx_arg(a[3])] if idx_arg(a[3]) else [])))
    if n == 'sclear':
        return 'while (%s.length) %s.removeProperty(%s.item(0));' % (S(a[0]), S(a[0]), S(a[0]))
    if n == 'rclass':
        return '%s = %s.constructor.name;' % (Rg(a[0]), O(a[1]))
    if n == 'expect':
        if a[1] == '=':
            return 'assert_equals(%s, %s, "expect");' % (lit(a[0]), lit(a[2]))
        round_js = '(function (v) { return String(v).replace(/[-+]?(\\d+\\.?\\d*|\\.\\d+)([eE][-+]?\\d+)?/g, function (m) { return String(parseFloat(parseFloat(m).toFixed(%d))); }); })' % int(a[1][6:])
        return 'assert_equals(%s(%s), %s(%s), "expect");' % (round_js, lit(a[0]), round_js, lit(a[2]))
    if n in ('fmsize', 'fmkey', 'fmat', 'fmget', 'fmhas', 'fmdelete'):
        m = '%s[%s]' % (O(a[1]), jstr(a[2]))
        call = {'fmsize': '%s.size' % m, 'fmkey': '[...%s.keys()][%s]' % (m, a[3] if len(a) > 3 else 0), 'fmat': '[...%s.values()][%s]' % (m, a[3] if len(a) > 3 else 0)}.get(n)
        if call is None:
            call = '%s.%s(%s)' % (m, n[2:], lit(a[3]))
        return '%s = %s;' % (Rg(a[0]), call)
    if n == 'numarr':
        count = int(a[1])
        return 'assert_array_equals(%s, [%s], %s);' % (lit(a[0]), ', '.join(lit(x) for x in a[2:2 + count]), jstr(a[2 + count]) if len(a) > 2 + count else '""')
    if n == 'fmset':
        return '%s[%s].set(%s, [%s]);' % (O(a[0]), jstr(a[1]), lit(a[2]), ', '.join(lit(x) for x in a[3:]))
    if n == 'fmclear':
        return '%s[%s].clear();' % (O(a[0]), jstr(a[1]))
    if n == 'rclear':
        return 'while (%s.cssRules.length) %s.deleteRule(0);' % (O(a[0]), O(a[0]))
    if n in ('deleterule', 'removerule'):
        arg = jstr(a[1][2:]) if a[1].startswith('s:') else a[1][2:]
        return '%s.%s(%s);' % (O(a[0]), 'deleteRule' if n == 'deleterule' else 'removeRule', arg)
    if n == 'addrule':
        return '%s = %s.addRule(%s);' % (Rg(a[0]), O(a[1]), ', '.join([jstr(a[2]), jstr(a[3])] + ([idx_arg(a[4])] if idx_arg(a[4]) else [])))
    if n == 'appendrule':
        return '%s.appendRule(%s);' % (O(a[0]), jstr(a[1]))
    if n == 'rset':
        return '%s[%s] = %s;' % (O(a[0]), jstr(a[1]), jstr(a[2]))
    if n == 'sdisabled':
        return '%s.disabled = %s;' % (O(a[0]), a[1])
    if n == 'mtext':
        return '%s = %s.mediaText;' % (Rg(a[0]), O(a[1]))
    if n == 'mlen':
        return '%s = %s.length;' % (Rg(a[0]), O(a[1]))
    if n == 'mitem':
        return '%s = %s%s;' % (Rg(a[0]), O(a[1]), '[%s]' % a[2] if a[3] == 'undefined' else '.item(%s)' % a[2])
    if n == 'mset':
        return '%s.mediaText = %s;' % (O(a[0]), jstr(a[1]))
    if n in ('mappend', 'mdelete'):
        return '%s.%s(%s);' % (O(a[0]), 'appendMedium' if n == 'mappend' else 'deleteMedium', jstr(a[1]))
    if n == 'rinst':
        return '%s = (%s instanceof %s);' % (Rg(a[0]), O(a[1]), a[2])
    if n == 'sfarr':   # assert_array_equals(Array.from(style), [items], MSG): the iteration of the block in the browser, not its `length` and `item()`
        count = int(a[1])
        return 'assert_array_equals(Array.from(%s), [%s], %s);' % (S(a[0]), ', '.join(lit(x) for x in a[2:2 + count]), jstr(a[2 + count]))
    if n == 'sinst':
        return '%s = (%s instanceof %s);' % (Rg(a[0]), S(a[1]), a[2])
    if n == 'rpcount':
        return '%s = %s.getParameters().length;' % (Rg(a[0]), O(a[1]))
    if n == 'rparam':   # a member of an element of getParameters(): undefined past the end, as the runner reads it
        return '%s = (function (p) { return p === undefined ? undefined : p[%s]; })(%s.getParameters()[%s]);' % (Rg(a[0]), jstr(a[3]), O(a[1]), a[2])
    if n == 'adoptset':
        return 'document.adoptedStyleSheets = [%s];' % ', '.join(O(x) for x in a)
    if n == 'adoptpush':
        return 'document.adoptedStyleSheets.push(%s);' % O(a[0])
    if n == 'adoptn':
        return '%s = document.adoptedStyleSheets.length;' % Rg(a[0])
    if n == 'adoptat':
        return '%s = document.adoptedStyleSheets[%s];' % (O(a[0]), a[1])
    if n == 'mql':
        return '%s = window.matchMedia(%s);' % (O(a[0]), jstr(a[1]))
    if n == 'mqread':
        return '%s = %s.%s;' % (Rg(a[0]), O(a[1]), a[2])
    if n == 'mqcss':
        # resources/matchmedia-utils.js query_is_css_parseable(), as the helper writes it (the runner does it on a constructed sheet)
        return ('%s = (function (query) { const style = document.createElement("style"); style.type = "text/css"; document.head.appendChild(style); const sheet = style.sheet; '
                'try { sheet.insertRule("@media " + query + "{}", 0); return sheet.cssRules.length == 1 && sheet.cssRules[0].media.mediaText != "not all"; } '
                'finally { while (sheet.cssRules.length) sheet.deleteRule(0); style.remove(); } })(%s);') % (Rg(a[0]), jstr(a[1]))
    if n == 'try':
        if a:
            TRY_REGS.append(a[0])
            return '%s = false; try {' % Rg(a[0])
        TRY_REGS.append(None)
        return 'try {'
    if n == 'endtry':
        reg = TRY_REGS.pop() if TRY_REGS else None
        if reg is not None:
            return '} catch (e) { %s = true; R.tm = e; }' % Rg(reg)   # a `try R`: R says whether the body threw, and `rethrow` throws what it did
        return '} catch (e) {}'
    if n == 'rethrow':
        return 'throw R.tm;'
    if n == 'throws':
        return 'assert_throws_%s(%s, function () {' % (a[0], jstr(a[1]) if a[0] == 'dom' else a[1])
    if n == 'endthrows':
        return '});'
    if n == 'csssupports':
        return '%s = CSS.supports(%s);' % (Rg(a[0]), ', '.join(jstr(x) for x in a[1:]))
    if n == 'smeth':
        if a[2] == 'length':
            return '%s = %s.length;' % (Rg(a[0]), lit(a[1]))
        if a[2] == 'charat':
            return '%s = %s[%s];' % (Rg(a[0]), lit(a[1]), lit(a[3]))
        if a[2] == 'stripws':
            return '%s = %s.replace(/\\s/g, "");' % (Rg(a[0]), lit(a[1]))
        return '%s = %s.%s(%s);' % (Rg(a[0]), lit(a[1]), a[2], ', '.join(lit(x) for x in a[3:]))
    if n == 'normv':
        return '%s = window.normalizeValue(%s);' % (Rg(a[0]), lit(a[1]))
    if n == 'cssescape':
        return '%s = CSS.escape(%s);' % (Rg(a[0]), jstr(a[1]))
    if n == 'csssupportsv':
        return '%s = CSS.supports(%s);' % (Rg(a[0]), ', '.join(lit(x) for x in a[1:]))
    if n == 'flushdoc':
        return 'document.body.offsetTop;'
    if n == 'select':
        return '%s = (%s ? %s : %s);' % (Rg(a[0]), lit(a[1]), lit(a[2]), lit(a[3]))
    if n == 'cmp':
        sym = {'eq': '===', 'ne': '!==', 'leq': '==', 'lne': '!=', 'lt': '<', 'gt': '>', 'le': '<=', 'ge': '>='}[a[1]]
        return '%s = (%s %s %s);' % (Rg(a[0]), lit(a[2]), sym, lit(a[3]))
    if n == 'mfn':
        return '%s = %s;' % (Rg(a[0]), ('Number.isInteger(%s)' if a[1] == 'isInteger' else 'Math.' + a[1] + '(%s)') % lit(a[2]))
    if n == 'not':
        return '%s = !%s;' % (Rg(a[0]), lit(a[1]))
    if n == 'fail':
        return 'assert_unreached(%s);' % jstr(a[0] if a else 'failed')
    if n == 'ptest':
        return ''   # the test is a promise_test (translate_script)
    if n == 'tlnow':
        return '%s = document.timeline.currentTime;' % Rg(a[0])
    if n == 'frame':
        return '%s = await new Promise(function (resolve) { requestAnimationFrame(resolve); });' % Rg(a[0])
    if n == 'advance':
        return 'await new Promise(function (resolve) { setTimeout(resolve, %s); });' % a[0]
    if n == 'lw':
        # an EventWatcher of testharness.js, with the timeout the page gave it (the frames of its first wait with one), which is how the page makes one
        budget = WATCH_BUDGET.get(a[0], 0)
        return 'R.w[%s] = new EventWatcher(t, %s, [%s]%s);' % (jstr(a[0]), E(a[1]), ', '.join(jstr(x) for x in a[2:]), ', () => waitForAnimationFrames(%d)' % budget if budget else '')
    if n == 'lstop':
        return 'R.w[%s].stop_watching();' % jstr(a[0])
    if n == 'lf':
        desc = a[2]
        if desc.startswith('assert_unreached: '):
            desc = desc[len('assert_unreached: '):]
        if desc.endswith('Reached unreachable code'):
            desc = desc[:-len('Reached unreachable code')].rstrip(' ')
        return '%s.addEventListener(%s, t.step_func(() => { assert_unreached(%s); }));' % (E(a[0]), jstr(a[1]), jstr(desc))
    if n in ('ewait', 'ewaito'):
        fields = ('type', 'propertyName', 'elapsedTime', 'pseudoElement')
        if a and a[-1] == '!swap':   # the plant `swap-event-fields`: the registers of an event's type and property name are filled the wrong way round
            a = a[:-1]
            fields = ('propertyName', 'type', 'elapsedTime', 'pseudoElement')
        if n == 'ewaito':
            regs = a[2:6]
            groups = [regs]
            call = 'await new Promise(function (resolve) { %s.addEventListener(%s, resolve, {once: true}); })' % (E(a[0]), jstr(a[1]))
            return 'ev = [%s]; ' % call + ' '.join(('%s = %s;' % (Rg(r), event_field('ev[0]', f))) for r, f in zip(regs, fields))
        count = int(a[3])
        types = a[4:4 + count]
        regs = a[4 + count:]
        record = a[2] == 'all'
        call = 'await R.w[%s].wait_for([%s], %s)' % (jstr(a[0]), ', '.join(jstr(x) for x in types), '{record: "all"}' if record else '{}')
        out = ['ev = %s;' % call]
        if not record:
            out.append('ev = [ev];')
        for i in range(count):
            for r, f in zip(regs[4 * i:4 * i + 4], fields):
                out.append('%s = %s;' % (Rg(r), event_field('ev[%d]' % (i if record else 0), f)))
        return ' '.join(out)
    if n == 'earm':
        # the call of wait_for() the page awaits later: the promise is kept for `ecoll`
        ARMED[a[0]] = a[2] == 'all'
        return 'R.q[%s] = R.w[%s].wait_for([%s], %s);' % (jstr(a[0]), jstr(a[0]), ', '.join(jstr(x) for x in a[4:4 + int(a[3])]), '{record: "all"}' if a[2] == 'all' else '{}')
    if n == 'ecoll':
        fields = ('type', 'propertyName', 'elapsedTime', 'pseudoElement')
        count = int(a[1])
        regs = a[2:]
        record = ARMED.pop(a[0])
        out = ['ev = await R.q[%s];' % jstr(a[0])]
        if not record:
            out.append('ev = [ev];')
        for i in range(count):
            for r, f in zip(regs[4 * i:4 * i + 4], fields):
                out.append('%s = %s;' % (Rg(r), event_field('ev[%d]' % (i if record else 0), f)))
        return ' '.join(out)
    if n == 'cnew':
        return 'R.c[%s] = %s;' % (jstr(a[0]), '[]' if a[1] == 'a' else a[2])
    if n == 'lcnt':
        return 'R.f[%s] = {el: %s, type: %s, fn: function () { R.c[%s] += %s; }}; R.f[%s].el.addEventListener(R.f[%s].type, R.f[%s].fn);' % (jstr(a[2]), E(a[0]), jstr(a[1]), jstr(a[2]), a[3], jstr(a[2]), jstr(a[2]), jstr(a[2]))
    if n == 'lcol':
        field = 'animationName' if a[3] == 'propertyName' and a[1].startswith('animation') else a[3]
        return 'R.f[%s] = {el: %s, type: %s, fn: function (e) { R.c[%s].push(e.%s); }}; R.f[%s].el.addEventListener(R.f[%s].type, R.f[%s].fn);' % (jstr(a[2]), E(a[0]), jstr(a[1]), jstr(a[2]), field, jstr(a[2]), jstr(a[2]), jstr(a[2]))
    if n == 'lrm':
        return 'R.f[%s].el.removeEventListener(R.f[%s].type, R.f[%s].fn);' % (jstr(a[0]), jstr(a[0]), jstr(a[0]))
    if n in ('cget', 'clen'):
        return '%s = R.c[%s]%s;' % (Rg(a[0]), jstr(a[1]), '.length' if n == 'clen' else '')
    if n == 'carr':
        count = int(a[1])
        return 'assert_array_equals(R.c[%s], [%s], %s);' % (jstr(a[0]), ', '.join(lit(x) for x in a[2:2 + count]), jstr(a[2 + count]))
    if n == 'carr2':
        return 'assert_array_equals(R.c[%s], R.c[%s], %s);' % (jstr(a[0]), jstr(a[1]), jstr(a[2]))
    if n == 'ebatch':
        count = int(a[1])
        names = a[2:2 + count]
        times = a[2 + count:2 + 2 * count]
        regs = a[2 + 2 * count:]
        evts = ', '.join('{type: %s, propertyName: %s, elapsedTime: %s, pseudoElement: %s}' % tuple(Rg(r) for r in regs[4 * i:4 * i + 4]) for i in range(count))
        return 'assert_end_event_batch_equal([%s], [%s], [%s], %s);' % (evts, ', '.join(jstr(x) for x in names), ', '.join(times), jstr(a[0][2:]))
    if n == 'assert_in_array':
        return 'assert_in_array(%s, [%s], %s);' % (lit(a[0]), ', '.join(lit(x) for x in a[1:-1]), jstr(a[-1]))
    if n.startswith('assert_'):
        return '%s(%s, %s);' % (n, ', '.join(lit(x) for x in a[:-1]), jstr(a[-1]))
    raise ValueError('the op %s has no replay' % n)


PLANTS = ('drop-assert', 'flip-expect', 'wrong-id', 'negate-cmp', 'swap-event-fields')


def plant_index(ops, plant):
    """The index in `ops` of the first op the plant concerns, or None."""
    for i, op in enumerate(ops):
        if plant == 'drop-assert' and op[0].startswith('assert_'):
            return i
        if plant == 'flip-expect' and op[0] == 'assert_equals' and op[2].startswith('s:'):
            return i
        if plant == 'wrong-id' and op[0] == 'elem' and op[2] == 'byid':
            return i
        if plant == 'negate-cmp' and op[0] == 'cmp':
            return i
        if plant == 'swap-event-fields' and op[0] == 'ewait':
            # an event whose property name some later operand reads (a wait whose event nothing asserts on shows no swap)
            count = int(op[4])
            regs = op[5 + count:]
            if any(('r:' + regs[4 * k + 1]) in later for k in range(count) for later in ops[i + 1:]):
                return i
    return None


def apply_plant(ops, plant):
    """The ops of a page with one mistranslation (for the controls): the first op the plant concerns."""
    at = plant_index(ops, plant)
    if at is None:
        return ops
    op = list(ops[at])
    if plant == 'drop-assert':
        return ops[:at] + ops[at + 1:]
    if plant == 'flip-expect':
        op[2] += 'X'
    elif plant == 'wrong-id':
        op[3] += 'X'
    elif plant == 'negate-cmp':
        op[2] = {'eq': 'ne', 'ne': 'eq', 'leq': 'lne', 'lne': 'leq', 'lt': 'ge', 'ge': 'lt', 'gt': 'le', 'le': 'gt'}[op[2]]
    elif plant == 'swap-event-fields':
        op.append('!swap')
    return ops[:at] + [op] + ops[at + 1:]


def script_bodies(ops):
    """The ops of each script, in order: [(end offset in bytes of the script, [ops])]."""
    scripts = []
    for op in ops:
        if op[0] == 'script':
            scripts.append((int(op[1]), []))
        elif scripts:
            scripts[-1][1].append(op)
    return scripts


WATCH_BUDGET = {}
ARMED = {}   # the watchers whose wait_for() the page called and has not yet awaited: whether it records every event


def translate_script(ops):
    """The JavaScript of one script's ops."""
    lines = ['var R = window.__R || (window.__R = {e: Object.create(null), s: Object.create(null), r: Object.create(null), l: Object.create(null), o: Object.create(null), w: Object.create(null), q: Object.create(null), c: Object.create(null), f: Object.create(null)});']
    WATCH_BUDGET.clear()
    del HSTACK[:]
    for op in ops:
        if op[0] in ('ewait', 'earm') and int(op[2]) and op[1] not in WATCH_BUDGET:
            WATCH_BUDGET[op[1]] = int(op[2])
    cur = None
    for op in ops:
        if op[0] == 'doc':
            continue
        if op[0] == 'test':
            cur = {'idx': op[1], 'name': op[2] if len(op) > 2 else '', 'body': [], 'cleanup': [], 'in_cleanup': False, 'promise': False}
            continue
        if op[0] == 'ptest':
            cur['promise'] = True
            continue
        if op[0] == 'cleanup':
            cur['in_cleanup'] = True
            continue
        if op[0] == 'end':
            body = ['  ' + x for x in cur['body']]
            if cur['cleanup']:
                body.insert(0, '  t.add_cleanup(function () {\n' + '\n'.join('    ' + x for x in cur['cleanup']) + '\n  });')
            if cur['promise']:
                body.insert(0, '  var ev;')
                lines.append('promise_test(async function (t) {\n' + '\n'.join(body) + '\n}, %s);' % jstr('%s|%s' % (cur['idx'], cur['name'])))
            else:
                lines.append('test(function (t) {\n' + '\n'.join(body) + '\n}, %s);' % jstr('%s|%s' % (cur['idx'], cur['name'])))
            cur = None
            continue
        stmt = translate(op)
        if cur is not None and cur['in_cleanup'] and op[0] == 'remove':
            # the cleanup is registered before the body runs (the page registers it after it has made the element): a body that failed before the element was made leaves nothing to remove, as the page's cleanup finds none
            stmt = 'if (%s) { %s }' % (E(op[1]), stmt)
        if cur is None:
            lines.append(stmt)
        else:
            cur['cleanup' if cur['in_cleanup'] else 'body'].append(stmt)
    return '\n'.join(lines) + '\n'


def replay_page(html, ends_to_spans, ops, plant=None):
    """The page's markup with each inline script's text replaced by the replay of the ops of that script."""
    if plant:
        ops = apply_plant(ops, plant)
    pieces, last = [], 0
    carried = []   # the ops of a helper script (src) that made objects at its top level: they are the first of the next inline script (the helper runs as it is in the page too)
    for end, body in script_bodies(ops):
        if end not in ends_to_spans:
            if all(op[0] == 'doc' for op in body):
                continue   # a modeled helper script (src): it runs as it is, and defines functions that no op calls
            carried += [op for op in body if op[0] not in ('script', 'doc')]
            continue
        a, b = ends_to_spans[end]
        pieces.append(html[last:a])
        pieces.append('\n' + translate_script(carried + list(body)))
        carried = []
        last = b
    if carried:
        raise ValueError('the top-level ops of a helper script, and no inline script after it')
    pieces.append(html[last:])
    return ''.join(pieces)


def spans_by_end(html):
    """{end offset in bytes of a script's end tag: (start, end) in characters of its text} for the inline scripts of the page, by the same scan the evaluator uses."""
    import cssom_eval as CE
    scan = CE.PageScan()
    scan.text = html
    for m in re.finditer('\n', html):
        scan.line_starts.append(m.end())
    scan.feed(html)
    scan.close()
    out = {}
    for (attrs, _text, _mark), end, span in zip(scan.scripts, scan.script_ends, scan.script_spans):
        if not attrs.get('src'):
            out[len(html[:end].encode('utf-8', 'surrogatepass'))] = span
    return out


def mirror(page_root, out_root, rel):
    """Make the directories of `rel` real under out_root, each entry of them a link to the page root's but the next step of the path, and return the path the page is written at."""
    parts = rel.split('/')
    for d in range(len(parts)):
        src_dir = os.path.join(page_root, *parts[:d])
        dst_dir = os.path.join(out_root, *parts[:d])
        if os.path.islink(dst_dir):
            os.unlink(dst_dir)
        fresh = not os.path.isdir(dst_dir)
        os.makedirs(dst_dir, exist_ok=True)
        if fresh:
            for name in os.listdir(src_dir):
                if name != parts[d]:
                    os.symlink(os.path.join(src_dir, name), os.path.join(dst_dir, name))
    dst = os.path.join(out_root, *parts)
    if os.path.islink(dst):
        os.unlink(dst)
    return dst


def generate(programs_path, page_root, out_root, pages=None, plants=None):
    """Write the replay pages; returns {page: program sha}."""
    plants = plants or {}
    progs = split_programs(open(programs_path, 'rb').read())
    done = {}
    for page in sorted(pages if pages is not None else progs):
        sha, html, ops = progs[page]
        dst = mirror(page_root, out_root, page)
        text = replay_page(html, spans_by_end(html), ops, plants.get(page))
        with open(dst, 'w', encoding='utf-8', errors='surrogatepass', newline='') as f:
            f.write(text)
        done[page] = sha
    return done


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    plants = {}
    pages = None
    argv = sys.argv[1:]
    for i, a in enumerate(argv):
        if a == '--plant':
            k, _, v = argv[i + 1].partition('=')
            plants[k] = v
        if a == '--pages':
            pages = [l.rstrip('\n') for l in open(argv[i + 1], encoding='utf-8') if l.strip()]
    plant_values = set(argv[i + 1] for i, a in enumerate(argv) if a in ('--plant', '--pages'))
    args = [a for a in args if a not in plant_values]
    done = generate(args[0], os.path.abspath(args[1]), os.path.abspath(args[2]), pages, plants)
    print('replay_gen: %d pages' % len(done))


if __name__ == '__main__':
    main()
