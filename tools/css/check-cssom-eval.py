#!/usr/bin/env python3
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
"""The evaluator's own tests: tools/css/eval-corpus/cases.txt run through tools/css/cssom_eval.py, and the evaluator seen to fail.

    check-cssom-eval.py              run the corpus
    check-cssom-eval.py --controls   run the corpus on copies of the evaluator with a defect planted in each (every one has to fail a case)
    check-cssom-eval.py --node       also run the pages of the corpus in node, where their assertions are checked by a real JavaScript engine

The corpus is not made of pages of the pin: each case is a page written for the evaluator, with a hand-checked outcome (and, where the outcome is an op, `has <fields of the op joined by |>`), so that an evaluator that unrolls a loop one iteration short,
adds a number to a string wrongly or reads a closure's variable from the wrong scope fails here, and not by passing a page of the suite it has misread.
"""
import importlib.util
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
CASES = os.path.join(HERE, 'eval-corpus', 'cases.txt')

# name, file, text (exactly once), replacement: the planted defects of the evaluator
PLANTS = [
    ('the-flag-of-a-catch-is-not-whether-the-body-threw', 'cssom_eval.py',
     "                            self.bind(('pid', name), Rt(r, 'b'), scope, 'assign')",
     "                            pass"),
    ('a-revealed-value-is-not-checked', 'cssom_eval.py',
     "        self.emit('expect', operand(v), mode, operand(value))",
     "        pass"),
    ('a-loop-on-a-count-nobody-revealed-is-run', 'cssom_eval.py',
     "        if used >= len(entries) or self.try_depth or self.guard_depth or self.block_depth:\n            raise Unmodeled('computed-value-expression')",
     "        if used >= len(entries):\n            return False"),
    ('the-rest-of-a-test-after-a-guarded-return-is-unguarded', 'cssom_eval.py',
     "        self.emit('iftrue' if negate else 'iffalse', operand(v))\n        self.guard_depth += 1\n        try:\n            for j, s in enumerate(rest):",
     "        self.emit('iftrue', 'b:true')\n        self.guard_depth += 1\n        try:\n            for j, s in enumerate(rest):"),
    ('the-loop-that-empties-a-declaration-does-nothing', 'cssom_eval.py',
     "        self.emit('sclear', style.name)",
     "        pass"),
    ('a-replacing-function-is-not-called', 'cssom_eval.py',
     "            return to_str(interp.call(rep, UNDEF, [m.group(0)] + [UNDEF if g is None else g for g in m.groups()] + [float(m.start()), s]))",
     "            return m.group(0)"),
    ('the-keys-of-a-feature-map-are-all-the-first', 'cssom_eval.py',
     "    return JArr([fmap_entry(interp, fm, i) for i in range(int(interp.reveal(fmap_size(interp, fm))))])",
     "    return JArr([fmap_entry(interp, fm, 0) for i in range(int(interp.reveal(fmap_size(interp, fm))))])"),
    ('a-guarded-write-into-a-page-object-is-read', 'cssom_eval.py',
     "                if held is not None and isinstance(held.vars.get(root), (JObj, JArr)):",
     "                if False:"),
    ('a-dropped-geometry-read-brings-no-style-up-to-date', 'cssom_eval.py',
     "        self.emit('flushdoc')",
     "        pass"),
    ('a-string-written-back-is-written-as-a-constant', 'cssom_eval.py',
     "        interp.emit('sattrsetv', st.name, key, operand(value))",
     "        interp.emit('sattrset', st.name, key, '')"),
    ('a-cut-of-a-string-loses-its-arguments', 'cssom_eval.py',
     "                    i.emit('smeth', r, operand(obj), key, *[operand(x) for x in args])",
     "                    i.emit('smeth', r, operand(obj), key)"),
    ('a-choice-of-the-library-is-made-by-the-page', 'cssom_eval.py',
     "        if isinstance(v, Rt) and v.kind in ('b', 's', 'any'):\n            return self.select(v, self.pure_operand(e[2], scope), self.pure_operand(e[3], scope))",
     "        if isinstance(v, Rt) and v.kind in ('b', 's', 'any'):\n            return self.pure_operand(e[2], scope)"),
    ('an-operand-that-changes-the-page-is-chosen-anyway', 'cssom_eval.py',
     "        if any(op[0] not in self.PURE_OPS for op in self.ops[n0:]) or",
     "        if"),
    ('the-index-of-a-rule-the-library-counts-is-zero', 'cssom_eval.py',
     "            self.emit('ruleat', n, obj.owner, 'r:' + key.reg, 'undefined')",
     "            self.emit('ruleat', n, obj.owner, '0', 'undefined')"),
    ('the-loop-that-empties-a-sheet-does-nothing', 'cssom_eval.py',
     "        self.emit('rclear', sheet.name)",
     "        pass"),
    ('a-pattern-with-no-case-is-matched-with-case', 'cssom_eval.py',
     "            v = self.get(v, 'toLowerCase', for_call=True).call(self, [])",
     "            pass"),
    ('a-pattern-of-operators-is-read-as-text', 'cssom_eval.py',
     "        if rx.flags not in ('', 'i') or not re.fullmatch(",
     "        if rx.flags not in ('', 'i') or False and not re.fullmatch("),
    ('parse-int-of-the-library-is-not-a-number', 'cssom_eval.py',
     "            self.emit('pint', r, operand(a[0]))",
     "            self.emit('pfloat', r, operand(a[0]))"),
    ('an-object-a-factory-made-is-asked-of-the-library', 'cssom_eval.py',
     "    if isinstance(v, Rt) and v.made:",
     "    if False:"),
    ('text-the-library-gave-is-written-back-as-a-constant', 'cssom_eval.py',
     "            interp.emit('tcsetv', el.name, operand(value))",
     "            interp.emit('tcset', el.name, '')"),
    ('a-rule-of-an-unpinned-draft-is-read', 'cssom_eval.py',
     "                if '@navigation' in text:",
     "                if False:"),
    ('array-from-a-style-compared-without-its-items', 'cssom_eval.py',
     "            self.emit('sfarr', a[0].name, len(a[1]), *([operand(x) for x in a[1]] + [msg]))",
     "            self.emit('sfarr', a[0].name, 0, msg)"),
    ('optional-chain-then-array-of-a-block-is-not-known', 'cssom_eval.py',
     "        if name == 'assert_array_equals' and a and isinstance(a[0], HostStyleItems):",
     "        if False:"),
    ('optional-chain-assertion-that-undefined-passes-is-read', 'cssom_eval.py',
     "            return\n        raise Unmodeled('host-optional-chain-assert')",
     "            return\n        return"),
    ('optional-chain-that-nothing-consumes-is-read', 'cssom_eval.py',
     "            if self.cur.opt_pending:\n                raise Unmodeled('host-optional-chain-unchecked')",
     "            if False:\n                raise Unmodeled('host-optional-chain-unchecked')"),
    ('optional-chain-is-not-noted', 'cssom_eval.py',
     "        self.cur.opt_used = True\n        self.cur.opt_pending = True",
     "        pass"),
    ('string-match-drops-the-groups', 'cssom_eval.py',
     "    return JArr([m.group(0)] + [UNDEF if g is None else g for g in m.groups()])",
     "    return JArr([m.group(0)])"),
    ('string-match-global-reads-one-match', 'cssom_eval.py',
     "    if rx.glob:\n        found = [m.group(0) for m in rx.re.finditer(s)]",
     "    if False:\n        found = [m.group(0) for m in rx.re.finditer(s)]"),
    ('optional-chain-over-a-rule-is-not-known', 'cssom_eval.py',
     "        if e[3] and isinstance(obj, HostElem) and obj.nullable:\n            raise Unmodeled('host-optional-chain')   # whether",
     "        if e[3] and isinstance(obj, (HostElem, HostObj)) and obj.nullable:\n            raise Unmodeled('host-optional-chain')   # whether"),
    ('get-parameters-default-value-not-compared', 'cssom_eval.py',
     "            for field in ('name', 'type', 'defaultValue'):\n                rr",
     "            for field in ('name', 'type'):\n                rr"),
    ('get-parameters-element-read-without-a-chain-is-modeled', 'cssom_eval.py',
     "        if isinstance(obj, HostParam) and not e[3]:",
     "        if isinstance(obj, HostParam) and False:"),
    ('style-instanceof-function-descriptors-not-asked', 'cssom_eval.py',
     "            if isinstance(a, HostStyle) and not a.computed and isinstance(b, HostCtor) and b.name == 'CSSFunctionDescriptors':",
     "            if isinstance(a, HostStyle) and not a.computed and isinstance(b, HostCtor) and False:"),
    ('keyframe-string-offset-read-as-a-number', 'cssom_eval.py',
     "    return {'s': to_str(v)}\n",
     "    return to_num(v)\n"),
    ('keyframe-string-offset-of-another-primitive-not-a-string', 'cssom_eval.py',
     "    if isinstance(v, float):\n        return v\n    return {'s': to_str(v)}",
     "    if isinstance(v, (float, bool)):\n        return float(v)\n    return {'s': to_str(v)}"),
    ('offline-list-counts-the-elements-of-a-templates-content', 'cssom_eval.py',
     "        if not declarative and not self.template_depth:\n",
     "        if not declarative:\n"),
    ('offline-list-is-made-after-the-script-changed-the-tree', 'cssom_eval.py',
     "or interp.mutated or interp.stale:\n        return None",
     "or False:\n        return None"),
    ('offline-list-takes-an-element-without-the-attribute', 'cssom_eval.py',
     "all(n.lower() in attrs for n in names)",
     "True"),
    ('offline-attribute-with-no-value-is-not-the-empty-string', 'cssom_eval.py',
     "                return el.attrs[a[0].lower()] or ''\n",
     "                return el.attrs[a[0].lower()]\n"),
    ('offline-list-takes-the-length-of-the-runtime-list', 'cssom_eval.py',
     "            if lst.known is not None:\n                return float(len(lst.known))\n",
     "            if False:\n                return float(len(lst.known))\n"),
    ('armed-wait-not-written-where-it-was-called', 'cssom_eval.py',
     "        it.ops.insert(w.op_pos, ('earm', w.watcher.name,",
     "        it.ops.insert(len(it.ops), ('earm', w.watcher.name,"),
    ('armed-wait-is-awaited-by-another-promise-first', 'cssom_eval.py',
     "                ev.sort(key=lambda w: not w.promise.reactions)",
     "                ev.sort(key=lambda w: w.promise.reactions != [])"),
    ('race-of-two-waits-is-modeled', 'cssom_eval.py',
     "            if sum(1 for p in ps if p.state == 'pending') > 1:",
     "            if False:"),
    ('animation-name-not-read-as-the-name-register', 'cssom_eval.py',
     "        return ev.fields['propertyName'] if key == 'animationName' else UNDEF",
     "        return UNDEF"),
    ('transition-event-has-an-animation-name', 'cssom_eval.py',
     "    if ev.etype in TRANSITION_EVENTS and key == 'animationName':\n        return UNDEF\n",
     ""),
    ('absent-id-found-by-the-runner', 'cssom_eval.py',
     "a[0][1:] not in interp.ids and not interp.ids_may_change():\n        return None",
     "False:\n        return None"),
    ('anchor-takes-a-target-property-of-its-own', 'cssom_eval.py',
     "(el.tag is not None and el.tag.lower() not in NOT_TARGET)",
     "True"),
    ('script-text-adds-every-write', 'cssom_eval.py',
     "            elif o[0] == 'tcset':\n                text = o[2]",
     "            elif o[0] == 'tcset':\n                text = (text or '') + o[2]"),
    ('array-method-applied-to-an-empty-array', 'cssom_eval.py',
     "                    return get_array_member(i, target, k, True).call(i, rest)",
     "                    return get_array_member(i, JArr(), k, True).call(i, rest)"),
    ('cell-not-announced', 'cssom_eval.py',
     "            self.emit('cnew', cell.name, kind, fmt_ms(cur) if kind == 'n' else '')\n",
     ""),
    ('counter-starts-from-zero', 'cssom_eval.py',
     "            self.emit('cnew', cell.name, kind, fmt_ms(cur) if kind == 'n' else '')",
     "            self.emit('cnew', cell.name, kind, '0')"),
    ('decrement-adds-one', 'cssom_eval.py',
     "kind, var, delta = 'n', st[3][1], 1.0 if st[1] == '++' else -1.0",
     "kind, var, delta = 'n', st[3][1], 1.0"),
    ('compound-subtraction-adds', 'cssom_eval.py',
     "st[3][1] if st[1] == '+=' else -st[3][1]",
     "st[3][1]"),
    ('removal-not-written-as-the-event-comes', 'cssom_eval.py',
     "                removals.append(('hrm' if cell in self.block_ids else 'lrm', cell))",
     "                pass"),
    ('counter-read-as-a-constant', 'cssom_eval.py',
     "            if isinstance(v, HostCell) and v.kind == 'n':\n                r = self.new_reg()",
     "            if False:\n                r = self.new_reg()"),
    ('listener-outside-a-test-is-a-cell', 'cssom_eval.py',
     "        if self.cur is None or parts is None or len(parts[2]) != 1",
     "        if parts is None or len(parts[2]) != 1"),
    ('to-fixed-rounds-half-even', 'cssom_eval.py',
     "n = int((Decimal(-x if neg else x) * 100).to_integral_value(rounding=ROUND_HALF_UP))",
     "n = int((Decimal(-x if neg else x) * 100).to_integral_value(rounding='ROUND_HALF_EVEN'))"),
    ('normalized-value-keeps-the-run-of-spaces', 'cssom_eval.py',
     "    return re.sub(r'\\s+', ' ', t)\n",
     "    return t\n"),
    ('get-animations-subtree-option-taken-as-false', 'cssom_eval.py',
     "                subtree = v\n        n = interp.new_node('g')",
     "                subtree = False\n        n = interp.new_node('g')"),
    ('empty-array-assertion-compared-with-one', 'cssom_eval.py',
     "self.runtime_assert('assert_equals', [Rt(r, 'n'), 0.0], msg)",
     "self.runtime_assert('assert_equals', [Rt(r, 'n'), 1.0], msg)"),
    ('computed-timing-read-as-the-timing', 'cssom_eval.py',
     "interp.emit('tget', r, t.anim, t.which, key)",
     "interp.emit('tget', r, t.anim, 'timing', key)"),
    ('animation-at-an-index-is-always-the-first', 'cssom_eval.py',
     "        interp.emit('aat', n, lst.name, key)\n        return HostAnim(n)",
     "        interp.emit('aat', n, lst.name, '0')\n        return HostAnim(n)"),
    ('margin-trim-written-as-any-property', 'cssom_eval.py',
     "    if key in ('marginTrim', 'margin-trim') and not st.computed:",
     "    if False and key in ('marginTrim', 'margin-trim') and not st.computed:"),
    ('guard-lets-a-push-to-an-array-of-the-page-through', 'cssom_eval.py',
     "            if isinstance(callee, tuple) and callee[0] == 'mem' and callee[2] in ARRAY_MUTATORS and not (isinstance(callee[1], tuple) and callee[1][0] == 'id' and (callee[1][1] in declared or (self.block_depth and callee[1][1] in self.block_cells))):\n                return False",
     "            if False:\n                return False"),
    ('loop-unrolled-one-short', 'cssom_eval.py',
     "            if test is not None and not self.truth(self.eval(test, loop)):\n                break\n            # a fresh binding",
     "            if test is not None and not self.truth(self.eval(test, loop)):\n                break\n            if test is not None and test[0] == 'bin' and test[1] == '<' and self.truth(self.eval(('bin', '>=', test[2], ('bin', '-', test[3], ('num', 1))), loop)):\n                break\n            # a fresh binding"),
    ('assert-not-equals-taken-as-equals', 'cssom_eval.py',
     "if strict_eq(a[0], a[1]) or (isinstance(a[0], float) and isinstance(a[1], float) and a[0] != a[0] and a[1] != a[1]):",
     "if not strict_eq(a[0], a[1]) or (isinstance(a[0], float) and isinstance(a[1], float) and a[0] != a[0] and a[1] != a[1]):"),
    ('second-assertion-taken-as-the-first', 'cssom_eval.py',
     "        if not same_value(a[0], a[1]):\n            raise AssertFail('assert_equals:",
     "        self.cur.nasserts = getattr(self.cur, 'nasserts', 0) + 1\n        if not same_value(a[0], a[1]) and self.cur.nasserts == 1:\n            raise AssertFail('assert_equals:"),
    ('function-inlined-with-the-callers-scope', 'cssom_eval.py',
     [("        scope = Scope(fn.scope, True)\n        if not node[3]:", "        scope = Scope(getattr(self, 'dyn', None) or fn.scope, True)\n        if not node[3]:"),
      ("            args = self.eval_args(e[2], scope)\n            if isinstance(fn, BoundMethod):", "            args = self.eval_args(e[2], scope)\n            self.dyn = scope\n            if isinstance(fn, BoundMethod):"),
      ("        args = self.eval_args(e[2], scope)\n        return self.call(fn, UNDEF, args)", "        args = self.eval_args(e[2], scope)\n        self.dyn = scope\n        return self.call(fn, UNDEF, args)")]),
    ('negative-zero-printed-as-minus-zero', 'cssom_eval.py',
     "    if x == 0:\n        return '0'\n    if x == int(x) and abs(x) < 9007199254740992:",
     "    if x == 0:\n        return '-0' if math.copysign(1, x) < 0 else '0'\n    if x == int(x) and abs(x) < 9007199254740992:"),
    ('closure-shares-the-loop-variable', 'cssom_eval.py',
     "            it = Scope(loop)\n            for n in names:",
     "            it = loop\n            for n in names:"),
    ('plus-of-a-number-and-a-string', 'cssom_eval.py',
     "            if isinstance(a, str) or isinstance(b, str):\n                r = to_str(a) + to_str(b)",
     "            if isinstance(a, str) and isinstance(b, str):\n                r = to_str(a) + to_str(b)"),
    ('unicode-brace-escape-truncated', 'extract-wpt-cssom.py',
     "            out.append(chr(int(body[i + 2:j], 16)))",
     "            out.append(chr(int(body[i + 2:j][:4], 16)))"),
    ('unmodeled-test-does-not-poison', 'cssom_eval.py',
     "            if func_may_change_world(body.node, self.funcs):",
     "            if False:"),
    ('step-limit-off', 'cssom_eval.py', "STEP_LIMIT = 400000", "STEP_LIMIT = 10 ** 15"),
    ('a-reject-after-a-resolve-is-a-rejection', 'cssom_eval.py',
     "        if p.locked:   # a resolve function has run (the already-resolved flag): a later reject does nothing, even while a promise it was resolved with is pending\n            return",
     "        if p.locked and p.state != 'pending':\n            return"),
    ('finally-runs-one-job-early', 'cssom_eval.py',
     "                    return self.then(rp, value_thunk(v), UNDEF)", "                    return v"),
    ('a-callback-left-by-a-sync-test-is-dropped', 'cssom_eval.py',
     "                if not is_promise and self.loop.outstanding():", "                if not is_promise and False:"),
    ('an-await-in-a-guarded-region-is-allowed', 'cssom_eval.py',
     "        if self.it.try_depth > 0 or self.it.guard_depth > 0:", "        if False:"),
    ('a-delay-that-is-a-string-is-zero', 'cssom_eval.py',
     "        if len(args) > 1 and not isinstance(args[1], float):\n            raise Unmodeled('host-setTimeout-delay')", "        if len(args) > 1 and not isinstance(args[1], float):\n            args = list(args[:1])"),
    ('the-window-is-assigned-by-any-script', 'cssom_eval.py',
     "    if not interp.in_helper or key.startswith('on')", "    if key.startswith('on')"),
    ('microtasks-run-last-in-first-out', 'cssom_eval.py', "            self.micro.popleft()()", "            self.micro.pop()()"),
    ('promise-test-runs-where-it-is-called', 'cssom_eval.py',
     "        rec = self.test_record(args)\n        self.queued.append((rec, args[0]))\n        return UNDEF",
     "        rec = self.test_record(args)\n        self.run_test(rec, args[0], True)\n        return UNDEF"),
    ('a-timer-lets-no-time-pass', 'cssom_eval.py', "        it.emit('advance', fmt_ms(w.ms))\n", "        pass\n"),
    ('two-waits-at-once-are-ordered-by-the-evaluator', 'cssom_eval.py',
     "        elif events:\n            if len(waits) != 1:\n                raise Unmodeled('concurrent-waits')",
     "        elif events:\n            if len(waits) != 1 and False:\n                raise Unmodeled('concurrent-waits')"),
    ('a-timer-and-a-frame-at-once-are-ordered-by-the-evaluator', 'cssom_eval.py',
     "            if frames or len(timers) != 1:\n                raise Unmodeled('concurrent-waits')",
     "            if False:\n                raise Unmodeled('concurrent-waits')"),
    ('the-events-of-css-animations-are-events-of-the-library', 'cssom_eval.py',
     "            if t not in TRANSITION_EVENTS and t not in ANIMATION_EVENTS:",
     "            if t not in TRANSITION_EVENTS and not t.startswith('animation'):"),
    ('a-listener-that-calls-anything-is-a-forbidden-event', 'cssom_eval.py',
     "    if call is None or call[1] != ('id', 'assert_unreached') or len(call[2]) > 1:\n        return None",
     "    if call is None or (call[1] != ('id', 'assert_unreached') and call[1] != ('id', 'assert_true')) or len(call[2]) > 1:\n        return None"),
    ('a-dropped-read-is-an-asserted-one', 'cssom_eval.py',
     "                self.ops[-1] = self.ops[-1] + ('flush',)\n", "                pass\n"),
    ('a-wait-for-without-an-outstanding-one-is-not-a-rejection', 'cssom_eval.py',
     "                if w.waiting:\n                    p = JPromise()", "                if w.waiting and False:\n                    p = JPromise()"),
    ('default-name-counter-not-advanced', 'cssom_eval.py',
     "            self.default_names += 1\n",
     "            self.default_names += 0\n"),
    ('shared-state-test-scored', 'cssom_eval.py',
     "                rec.reason = 'shared-state'\n        except Unmodeled as u:",
     "                rec.reason = None\n        except Unmodeled as u:"),
    ('prefix-offset-in-characters', 'cssom_eval.py',
     "it.enter_script(len(text[:end].encode('utf-8', 'surrogatepass')), [i for",
     "it.enter_script(end, [i for"),
    ('prefix-offset-one-short', 'cssom_eval.py',
     "            self.ops.append(('doc', str(end)))",
     "            self.ops.append(('doc', str(end - 1)))"),
    ('mutation-does-not-freeze-the-document', 'cssom_eval.py',
     "        if fields[0] in MUTATING_OPS:\n            self.mutated = True",
     "        if False:\n            self.mutated = True"),
    ('null-written-as-the-word', 'cssom_eval.py',
     "    return '' if v is None else to_str(v)",
     "    return to_str(v)"),
    ('style-assignment-not-forwarded', 'cssom_eval.py',
     "    if key == 'style':\n        # [PutForwards=cssText]",
     "    if key == 'style-':\n        # [PutForwards=cssText]"),
    ('element-identity-by-lookup', 'cssom_eval.py',
     "(isinstance(a, (HostElem, HostObj)) or isinstance(b, (HostElem, HostObj))) and not isinstance(a, Rt) and not isinstance(b, Rt) and a is not b:\n            # whether",
     "(isinstance(a, (HostElem, HostObj)) or isinstance(b, (HostElem, HostObj))) and not isinstance(a, Rt) and not isinstance(b, Rt) and False:\n            # whether"),
    ('supports-drops-the-value', 'cssom_eval.py',
     "            args = [to_str(x) for x in a[:2]]",
     "            args = [to_str(x) for x in a[:1]]"),
    ('minus-zero-operand-lost', 'cssom_eval.py',
     "        return 'n:' + ('-0' if v == 0 and math.copysign(1.0, v) < 0 else js_num_str(v))",
     "        return 'n:' + js_num_str(v)"),
    ('insert-before-reference-and-child-swapped', 'cssom_eval.py',
     "        i.emit('insertbefore', el.name, child.name, ref)",
     "        i.emit('insertbefore', el.name, ref, child.name)"),
    ('replace-child-arguments-swapped', 'cssom_eval.py',
     "                fields = [need_node(x, op).name for x in a[:nargs]]",
     "                fields = [need_node(x, op).name for x in reversed(a[:nargs])]"),
    ('append-converts-a-number-as-python-does', 'cssom_eval.py',
     "        return 's:' + to_str(v)\n    raise Unmodeled('host-node-argument')",
     "        return 's:' + str(v)\n    raise Unmodeled('host-node-argument')"),
    ('a-node-that-may-not-exist-taken-as-there', 'cssom_eval.py',
     "    if isinstance(v, (HostElem, HostObj)) and v.nullable:\n        raise Unmodeled('host-node-may-be-null')\n",
     ""),
    ('guard-loses-its-else', 'cssom_eval.py',
     "            self.emit('else')\n",
     "            pass\n"),
    ('guard-lets-a-page-variable-be-assigned', 'cssom_eval.py',
     "                if any(n not in declared for n in pattern_names(t)):\n                    return False",
     "                pass"),
    ('node-list-is-not-a-snapshot', 'cssom_eval.py',
     "    n = interp.new_node('l')\n    interp.emit('qsa', n, root, a[0])\n    return HostList(n, None, 'static', offline_matches(interp, root, a[0]))",
     "    return HostList(root, a[0])"),
    ('rule-list-item-read-as-an-index', 'cssom_eval.py',
     "                return at(i, int(a[0]), 'null')\n            return BoundMethod(item)\n        return at(interp, int(key), 'undefined')\n    raise Unmodeled('dom-cssRules-' + key)",
     "                return at(i, int(a[0]), 'undefined')\n            return BoundMethod(item)\n        return at(interp, int(key), 'undefined')\n    raise Unmodeled('dom-cssRules-' + key)"),
    ('insert-rule-index-dropped', 'cssom_eval.py',
     "text_arg(a, 0, 'insertRule'), index_field(a[1] if len(a) > 1 else UNDEF, 'insertRule', True))",
     "text_arg(a, 0, 'insertRule'), index_field(UNDEF, 'insertRule'))"),
    ('assert-throws-body-run-outside-the-block', 'cssom_eval.py',
     "        self.emit('throws', kind, name)\n        self.call(fn, UNDEF, [])\n        self.emit('endthrows')",
     "        self.call(fn, UNDEF, [])\n        self.emit('throws', kind, name)\n        self.emit('endthrows')"),
    ('constructed-sheet-options-dropped', 'cssom_eval.py',
     "            self.emit('newsheet', n, media, disabled)",
     "            self.emit('newsheet', n, 'u:', 'b:false')"),
    ('adopted-sheets-assignment-ignored', 'cssom_eval.py',
     "        interp.emit('adoptset', *[x.name for x in value])\n        return",
     "        return"),
    ('instanceof-reads-the-wrong-class', 'cssom_eval.py',
     "                self.emit('rinst', r, a.name, b.name)",
     "                self.emit('rinst', r, a.name, 'CSSRule')"),
    ('sheet-that-may-not-exist-taken-as-there', 'cssom_eval.py',
     "    if isinstance(v, (HostElem, HostObj)) and v.nullable:\n        raise Unmodeled('host-node-may-be-null')",
     "    if isinstance(v, HostElem) and v.nullable:\n        raise Unmodeled('host-node-may-be-null')"),
    ('try-around-an-op-dropped', 'cssom_eval.py',
     "                    self.ops.insert(n0, ('try',))\n",
     "                    pass\n"),
    ('expando-of-a-rule-forwarded-as-an-attribute', 'cssom_eval.py',
     "        if key not in RULE_WRITABLE:",
     "        if False:"),
    ('optional-chain-over-a-node-that-may-not-exist-taken-as-there', 'cssom_eval.py',
     "        if e[3] and isinstance(obj, HostElem) and obj.nullable:\n            raise Unmodeled('host-optional-chain')   # whether the chain stops is a fact of the document\n",
     ""),
    ('catch-with-statements-dropped', 'cssom_eval.py',
     "if handler != ('block', []):",
     "if False:"),
    ('promise-generation-read-as-the-finished-one', 'cssom_eval.py',
     "interp.emit('pgen', r, an.name, key)",
     "interp.emit('pgen', r, an.name, 'finished')"),
    ('promise-identity-compares-a-generation-with-itself', 'cssom_eval.py',
     "self.runtime_assert(name, [x.gen, y.gen], msg)",
     "self.runtime_assert(name, [x.gen, x.gen], msg)"),
    ('expected-rejection-waited-for-as-a-fulfilment', 'cssom_eval.py',
     "p = self.loop.wait_promise('hostpromise', host=subject, expect='rej', reg=r)",
     "p = self.loop.wait_promise('hostpromise', host=subject, expect='', reg=r)"),
    ('rejects-dom-expects-another-name', 'cssom_eval.py',
     "expect='dom:' + a[1])",
     "expect='dom:AbortError')"),
    ('timeline-arithmetic-written-as-addition', 'cssom_eval.py',
     "self.emit('calc', r, op, operand(a), operand(b))\n                return Rt(r, 'n', any(",
     "self.emit('calc', r, '+', operand(a), operand(b))\n                return Rt(r, 'n', any("),
    ('null-start-time-written-as-zero', 'cssom_eval.py',
     "interp.emit('asetv', an.name, key, 'N:')",
     "interp.emit('asetv', an.name, key, 'n:0')"),
    ('method-argument-dropped', 'cssom_eval.py',
     "i.emit('am', an.name, key, *args)",
     "i.emit('am', an.name, key)"),
    ('class-string-read-as-the-play-state', 'cssom_eval.py',
     "self.emit('aget', r, a[0].name, 'className')",
     "self.emit('aget', r, a[0].name, 'playState')"),
    ('parse-float-reads-another-string', 'cssom_eval.py',
     "self.emit('pfloat', r, operand(a[0]))",
     "self.emit('pfloat', r, 's:0')"),
    ('string-set-on-an-animation-is-not-a-number', 'cssom_eval.py',
     "            number = to_num(value)   # the conversion of the IDL (`CSSNumberish`, `double`): a string is read as a number",
     "            number = 0.0   # the conversion of the IDL (`CSSNumberish`, `double`): a string is read as a number"),
    ('animation-object-written-as-a-rule-object', 'cssom_eval.py',
     "        return 'a:' + v.name   # an Animation object",
     "        return 'o:' + v.name   # an Animation object"),
    ('insert-rule-index-of-a-register-taken-as-none', 'cssom_eval.py',
     "    if runtime and isinstance(v, Rt) and v.kind == 'n':\n        return 'r:' + v.reg\n",
     "    if runtime and isinstance(v, Rt) and v.kind == 'n':\n        return 'u:'\n"),
    ('legacy-code-name-kept-as-written', 'cssom_eval.py',
     "self.throws('dom', LEGACY_DOM_ERRORS.get(a[0], a[0]), a[1])",
     "self.throws('dom', a[0], a[1])"),
    ('text-content-null-written-as-the-word', 'cssom_eval.py',
     "        interp.emit('tcset' if key == 'textContent' else 'ihset', el.name, null_empty(value))",
     "        interp.emit('tcset' if key == 'textContent' else 'ihset', el.name, to_str(value))"),
    ('animate-options-number-written-as-the-delay', 'cssom_eval.py',
     "        return json.dumps({'timing': {'duration': v}})",
     "        return json.dumps({'timing': {'delay': v}})"),
    ('keyframes-of-an-indexed-object-lose-the-single-value', 'cssom_eval.py',
     "                out['props'].append([k, [js_dom_string(x)]])",
     "                out['props'].append([k, []])"),
    ('null-element-of-the-keyframes-is-an-empty-keyframe-object', 'cssom_eval.py',
     "    if v is None or v is UNDEF:\n        return None\n    if not isinstance(v, JObj):\n        raise Unmodeled('animate-keyframe-type')",
     "    if v is None or v is UNDEF:\n        return {'props': []}\n    if not isinstance(v, JObj):\n        raise Unmodeled('animate-keyframe-type')"),
    ('effect-of-an-animation-is-read-of-the-wrong-animation', 'cssom_eval.py',
     "        interp.emit('aeff', n, an.name)",
     "        interp.emit('aeff', n, 'a0')"),
    ('effect-identity-is-compared-as-an-animation', 'cssom_eval.py',
     "        return 'f:' + v.anim   # an effect: two are the same when they are the same effect, which the runner knows",
     "        return 'a:' + v.anim"),
    ('commit-styles-is-not-a-method-of-the-model', 'cssom_eval.py',
     "'updatePlaybackRate': 1, 'commitStyles': 0}",
     "'updatePlaybackRate': 1}"),
    ('duration-null-written-as-the-number-zero', 'cssom_eval.py',
     "            out[k] = to_num(x) if isinstance(x, float) else to_str(x)",
     "            out[k] = x if isinstance(x, str) else to_num(x)"),
    ('animate-id-dropped', 'cssom_eval.py',
     "            interp.emit('aset', n, 'id', js_dom_string(options['id']))",
     "            pass"),
    ('effect-that-may-be-null-taken-as-there', 'cssom_eval.py',
     "    if isinstance(v, HostEffect) and v.nullable:\n        raise Unmodeled('host-effect-may-be-null')   # `animation.effect` may be null: a fact of the library\n",
     ""),
    ('a-template-is-not-read', 'cssom_eval.py',
     "    if scan.links or scan.odd:\n        return unread('links-templates-or-frames:%s' % ', '.join(str(x) for x in (scan.links[:1] or scan.odd[:1])))",
     "    if scan.links or scan.templates or scan.odd:\n        return unread('links-templates-or-frames:%s' % ', '.join(str(x) for x in (scan.links[:1] or ['template'] * bool(scan.templates) or scan.odd[:1])))"),
    ('a-removed-template-is-still-there', 'cssom_eval.py',
     "                if not harmless(o[1]):\n                    return True\n            elif o[0] == 'removechild':",
     "                if False:\n                    return True\n            elif o[0] == 'removechild':"),
    ('a-string-method-folds-a-position-it-dropped', 'cssom_eval.py',
     "                    if len(args) != want or (want and not (isinstance(args[0], str) or (isinstance(args[0], Rt) and args[0].kind in ('s', 'any')))):",
     '                    if False:'),
    ('a-member-of-unknown-type-has-the-methods-of-an-array', 'cssom_eval.py',
     "            if obj.kind == 'any' and (key == 'length' or key in ('indexOf', 'includes')):",
     '            if False:'),
    ('a-listener-body-may-change-the-pages-variables', 'cssom_eval.py',
     '            safe = self.guard_safe(check, declared) and not self.assigns_member(body)',
     '            safe = True'),
    ('a-listener-body-outlives-its-wait-unseen', 'cssom_eval.py',
     '                if w.persistent:\n                    self.body_live = True',
     '                if False:\n                    self.body_live = True'),
    ('a-list-with-something-in-it-is-a-cell', 'cssom_eval.py',
     '        cells_to_be = {n for n in names_pushed if (fn.scope.lookup(n) is not None and isinstance(fn.scope.lookup(n).vars[n], JArr) and len(fn.scope.lookup(n).vars[n]) == 0)}',
     '        cells_to_be = {n for n in names_pushed if (fn.scope.lookup(n) is not None and isinstance(fn.scope.lookup(n).vars[n], JArr))}'),
    ('register-plus-string-is-not-a-concatenation', 'cssom_eval.py',
     "            if op == '+' and (is_string_like(a) or is_string_like(b)):",
     "            if False and op == '+' and (is_string_like(a) or is_string_like(b)):"),
    ('negated-register-is-not-minus-one-times-it', 'cssom_eval.py',
     "            self.emit('calc', r, '*', operand(v), 'n:-1')",
     "            self.emit('calc', r, '*', operand(v), 'n:1')"),
    ('isnan-of-a-register-asks-another-register', 'cssom_eval.py',
     "            self.emit('isnan', r, operand(a[0]))",
     "            self.emit('isnan', r, 'n:0')"),
    ('template-with-a-register-keeps-its-empty-parts', 'cssom_eval.py',
     "            return self.concat([p for p in parts if not (isinstance(p, str) and p == '')])",
     "            return self.concat([p for p in parts])"),
    ('an-element-with-content-may-move-a-template', 'cssom_eval.py',
     "            return node in made or (node in byid and byid[node] in self.empty_ids and byid[node] not in self.template_ids)",
     "            return node in made or (node in byid and byid[node] not in self.template_ids)"),
    ('text-in-an-element-leaves-it-empty', 'cssom_eval.py',
     "        if data.strip():\n            self.open_empty = None",
     "        if False:\n            self.open_empty = None"),
    ('a-register-for-setProperty-is-written-as-a-string', 'cssom_eval.py',
     "                i.emit('ssetv', st.name, a[0], operand(a[1]),",
     "                i.emit('sset', st.name, a[0], operand(a[1]),"),
    ('a-foreach-body-may-assign-to-a-member-of-another-object', 'cssom_eval.py',
     "                if isinstance(t, tuple) and t[0] == 'mem' and t[1] != ('id', param):",
     "                if False and isinstance(t, tuple) and t[0] == 'mem' and t[1] != ('id', param):"),
    ('a-foreach-body-may-change-a-variable-of-the-page', 'cssom_eval.py',
     "        safe = interp.guard_safe(body, declared) and not foreign_member(body)",
     "        safe = not foreign_member(body)"),
    ('a-foreach-body-is-written-once-per-animation-of-the-list-it-knows', 'cssom_eval.py',
     "    interp.emit('aeach', node, lst.name)",
     "    interp.emit('aeach', node, 'g0')"),
]


def load_cases():
    cases, cur, in_page = [], None, False
    for line in open(CASES, encoding='utf-8'):
        if line.startswith('#') and cur is None:
            continue
        if line.startswith('=== '):
            cur = {'name': line[4:].strip(), 'tests': None, 'outcome': {}, 'names': {}, 'has': [], 'unread': False, 'page': []}
            cases.append(cur)
            in_page = False
        elif cur is not None and not in_page:
            line = line.rstrip('\n')
            if line == '---':
                in_page = True
            elif line.startswith('tests '):
                cur['tests'] = int(line.split()[1])
            elif line.startswith('outcome '):
                _, k, what = line.split(None, 2)
                cur['outcome'][int(k)] = what.strip()
            elif line.startswith('reveal '):
                _, key, value = line.split(' ', 2)   # a line of CSS_CSSOM_SCRIPT_REVEALS for the case's page
                v = value[2:]
                cur.setdefault('reveals', {}).setdefault(key, []).append(('=', v if value[0] == 's' else float(v) if value[0] == 'n' else v == 'true'))
            elif line.startswith('has '):
                cur['has'].append(line[4:])
            elif line.startswith('seq '):
                cur.setdefault('seq', []).append(line[4:].split(';'))
            elif line.startswith('name '):
                _, k, what = line.split(None, 2)
                cur['names'][int(k)] = what
            elif line == 'unread':
                cur['unread'] = True
        elif cur is not None:
            cur['page'].append(line)
    for c in cases:
        c['page'] = ''.join(c['page'])
    return cases


def load_evaluator(directory):
    sys.path.insert(0, directory)
    for name in ('cssom_js', 'cssom_eval', 'extract_wpt_cssom_tokens'):
        sys.modules.pop(name, None)
    spec = importlib.util.spec_from_file_location('cssom_eval', os.path.join(directory, 'cssom_eval.py'))
    mod = importlib.util.module_from_spec(spec)
    sys.modules['cssom_eval'] = mod
    spec.loader.exec_module(mod)
    sys.path.pop(0)
    return mod


NORMALIZE_TABLE = os.path.join(HERE, 'eval-corpus', 'normalize-value.json')

# `roundNumbers` and `normalizeValue` of css/support/interpolation-testcommon.js, as the helper writes them (the pin is not needed here): what node answers for each value of NORMALIZE_TABLE is
# the table's answer, and what the evaluator's port (``normalize_value``, which folds the values a page writes) and the runner's (``normv``, tools/conformance/css_cssom_script_suite.c) answer has to be the same
NORMALIZE_JS = r"""
function roundNumbers(value) {
  return value.
      replace(/-?\d*\.\d+(e-?\d+)?/g, function(n) {
        return (parseFloat(n).toFixed(2)).
            replace(/\.\d+/, function(m) {
              return m.replace(/0+$/, '');
            }).
            replace(/\.$/, '').
            replace(/^-0$/, '0');
      });
}
function normalizeValue(value) {
  return roundNumbers(value).
      replace(/([\w\d.]+|[^\s])/g, '$1 ').
      replace(/\s+/g, ' ');
}
const cases = JSON.parse(require('fs').readFileSync(0, 'utf8'));
console.log(JSON.stringify(cases.map(normalizeValue)));
"""


def normalize_problems(E):
    table = json.load(open(NORMALIZE_TABLE, encoding='utf-8'))
    return ['normalizeValue(%r): the evaluator folds %r, the table (node) has %r' % (c, E.normalize_value(c), e)
            for c, e in zip(table['cases'], table['expect']) if E.normalize_value(c) != e]


def run_cases(E, cases):
    problems = normalize_problems(E)
    for c in cases:
        res = E.evaluate_page('corpus/%s.html' % c['name'], c['page'], reveals=c.get('reveals', {}))
        if c['unread']:
            if res is not None:
                problems.append('%s: the page is read and should be left unread' % c['name'])
            continue
        if res is None:
            problems.append('%s: the page is left unread' % c['name'])
            continue
        if len(res.tests) != c['tests']:
            problems.append('%s: %d tests, expected %d' % (c['name'], len(res.tests), c['tests']))
            continue
        for k, t in enumerate(res.tests):
            want = c['outcome'].get(k, 'ok')
            ops = []
            if t.reason is None:
                grab = False
                for op in res.ops:
                    if op[0] == 'test':
                        grab = int(op[1]) == k
                    elif grab:
                        ops.append(op)
            have = 'unmodeled:' + t.reason if t.reason is not None else ('fail' if any(o[0] == 'fail' for o in ops) else 'ok')
            if have != want:
                problems.append('%s: test %d is %s, expected %s' % (c['name'], k, have, want))
        lines = ['|'.join(op) for op in res.ops]
        for needle in c['has']:
            if not any((l == needle[:-1]) if needle.endswith('$') else l.startswith(needle) for l in lines):
                problems.append('%s: the program has no op that starts with %r' % (c['name'], needle))
        for chain in c.get('seq', []):
            at = 0
            for need in chain:
                while at < len(lines) and not lines[at].startswith(need):
                    at += 1
                if at == len(lines):
                    problems.append('%s: the program has no op that starts with %r after the ones before it in %r' % (c['name'], need, chain))
                    break
                at += 1
        for k, name in c['names'].items():
            if k < len(res.tests) and res.tests[k].name != name:
                problems.append('%s: test %d is named %r, expected %r' % (c['name'], k, res.tests[k].name, name))
    return problems


def node_normalize_check():
    table = json.load(open(NORMALIZE_TABLE, encoding='utf-8'))
    node = shutil.which('node')
    if not node:
        return ['node is not installed: the normalizeValue table is not checked']
    r = subprocess.run([node, '-e', NORMALIZE_JS], input=json.dumps(table['cases']), capture_output=True, text=True, timeout=60)
    if r.returncode != 0:
        return ['node failed on the normalizeValue table: %s' % r.stderr.strip()[:200]]
    got = json.loads(r.stdout)
    return ['normalizeValue(%r): node answers %r, the table has %r' % (c, g, e) for c, g, e in zip(table['cases'], got, table['expect']) if g != e]


def node_check(cases):
    """The pages whose tests are all meant to hold (and the ones meant to fail) run under node, with a minimal testharness: a real engine agrees with the hand-checked outcomes."""
    node = shutil.which('node')
    if not node:
        print('check-cssom-eval: node is not available; the cases were checked by hand only')
        return []
    shim = r"""
const results = []; let cur = null; let nameCounter = 0;
function fail(m) { const e = new Error(m); e.assertion = true; throw e; }
function same(a, b) { return Object.is(a, b); }
global.assert_equals = (a, b) => { if (!same(a, b)) fail('assert_equals ' + a + ' ' + b); };
global.assert_not_equals = (a, b) => { if (a === b) fail('assert_not_equals'); };
global.assert_true = (a) => { if (a !== true) fail('assert_true'); };
global.assert_false = (a) => { if (a !== false) fail('assert_false'); };
global.assert_in_array = (a, arr) => { if (!arr.includes(a)) fail('assert_in_array'); };
global.assert_array_equals = (a, b) => { if (a.length !== b.length || !a.every((x, i) => same(x, b[i]))) fail('assert_array_equals'); };
global.assert_approx_equals = (a, b, e) => { if (Math.abs(a - b) > e) fail('assert_approx_equals'); };
global.assert_greater_than = (a, b) => { if (!(a > b)) fail('gt'); };
global.assert_less_than = (a, b) => { if (!(a < b)) fail('lt'); };
global.test = (fn, name) => { const k = results.length; results.push(null); const t = { add_cleanup(f) { this.c.push(f); }, c: [] }; let ok = true; try { fn.call(t, t); } catch (e) { if (!e.assertion) throw e; ok = false; } for (const f of t.c.reverse()) { try { f(); } catch (e) {} } results[k] = ok; };
global.__chain = Promise.resolve();
global.promise_test = (fn, name) => { const k = results.length; results.push(null); global.__chain = global.__chain.then(async () => { const t = { add_cleanup(f) { this.c.push(f); }, c: [] }; let ok = true; try { await fn.call(t, t); } catch (e) { if (!e.assertion) throw e; ok = false; } for (const f of t.c.reverse()) { try { f(); } catch (e) {} } results[k] = ok; }); };
global.document = { body: { setAttribute() {}, removeAttribute() {} }, getElementById() { return {}; } };
global.getComputedStyle = () => ({});
"""
    problems = []
    for c in cases:
        uses = re.search(r'getComputedStyle|CSS\.|CSS[A-Z]\w*|document\.|assert_throws|class A|undefinedName|while \(true\) \{ \}|requestAnimationFrame|EventWatcher|setTimeout|window\.', c['page'])
        if c['unread'] or uses and 'cleanup' not in c['name'] or any(v.startswith('unmodeled:') for v in c['outcome'].values()):
            continue   # (a case whose outcome is a refusal says nothing a JavaScript engine can check)
        scripts = re.findall(r'<script>(.*?)</script>', c['page'], re.S)
        with tempfile.NamedTemporaryFile('w', suffix='.js', delete=False) as f:
            f.write(shim + '\n' + '\n'.join(scripts) + '\nglobal.__chain.then(() => console.log(JSON.stringify(results)));\n')
            path = f.name
        p = subprocess.run([node, path], capture_output=True, text=True, timeout=60)
        os.unlink(path)
        if p.returncode != 0:
            problems.append('%s: node failed: %s' % (c['name'], p.stderr.strip().splitlines()[-1] if p.stderr.strip() else p.returncode))
            continue
        import json
        got = json.loads(p.stdout.strip().splitlines()[-1])
        if len(got) != c['tests']:
            problems.append('%s: node ran %d tests, expected %d' % (c['name'], len(got), c['tests']))
            continue
        for k, ok in enumerate(got):
            want = c['outcome'].get(k, 'ok')
            if (want == 'ok') != ok:
                problems.append('%s: node says test %d %s, the case says %s' % (c['name'], k, 'passes' if ok else 'fails', want))
    return problems


def main():
    cases = load_cases()
    if '--controls' in sys.argv:
        failed = 0
        with tempfile.TemporaryDirectory() as scratch:
            for plant in PLANTS:
                name, fname, old = plant[0], plant[1], plant[2]
                new = plant[3] if len(plant) > 3 else None
                d = os.path.join(scratch, name)
                os.makedirs(d)
                for f in ('cssom_eval.py', 'cssom_js.py', 'extract-wpt-cssom.py'):
                    shutil.copy(os.path.join(HERE, f), os.path.join(d, f))
                path = os.path.join(d, fname)
                text = open(path, encoding='utf-8').read()
                pairs = old if isinstance(old, list) else [(old, new)]
                bad = [o for o, _ in pairs if text.count(o) != 1]
                if bad:
                    print('control %s: the text to plant is found %d times in %s, not once' % (name, text.count(bad[0]), fname))
                    failed += 1
                    continue
                for o, n in pairs:
                    text = text.replace(o, n)
                open(path, 'w', encoding='utf-8').write(text)
                runner = ("import sys, importlib.util; sys.argv=['x']; spec=importlib.util.spec_from_file_location('c', %r); m=importlib.util.module_from_spec(spec); spec.loader.exec_module(m); "
                          "E=m.load_evaluator(%r); p=m.run_cases(E, m.load_cases()); print('\\n'.join(p)); sys.exit(1 if p else 0)" % (os.path.join(HERE, 'check-cssom-eval.py'), d))
                try:
                    r = subprocess.run([sys.executable, '-c', runner], capture_output=True, text=True, timeout=60)
                    caught = r.returncode != 0
                    why = (r.stdout.strip().splitlines() or [''])[0]
                except subprocess.TimeoutExpired:
                    caught, why = True, 'the evaluator did not stop'
                if not caught:
                    print('control %s: the corpus does not fail on the planted defect' % name)
                    failed += 1
                else:
                    print('control %s: caught (%s)' % (name, why[:90]))
        if failed:
            return 1
        print('eval corpus: %d defects planted, all caught' % len(PLANTS))
        return 0
    E = load_evaluator(HERE)
    problems = run_cases(E, cases)
    if '--node' in sys.argv:
        problems += node_check(cases)
        problems += node_normalize_check()
    if problems:
        print('\n'.join(problems))
        return 1
    print('eval corpus: %d cases, as expected' % len(cases))
    return 0


if __name__ == '__main__':
    sys.exit(main())
