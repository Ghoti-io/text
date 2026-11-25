// SPDX-License-Identifier: LGPL-3.0-only
//
// Copyright (C) 2026 Corey Pennycuff
//
// This file is part of Ghoti.io Text.
//
// Ghoti.io Text is free software: you can redistribute it and/or modify it
// under the terms of the GNU Lesser General Public License version 3 as
// published by the Free Software Foundation.
//
// Ghoti.io Text is distributed in the hope that it will be useful, but WITHOUT
// ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
// FITNESS FOR A PARTICULAR PURPOSE.  See the GNU Lesser General Public License
// for more details.
//
// You should have received a copy of the GNU Lesser General Public License
// along with this program.  If not, see <https://www.gnu.org/licenses/>.

// The browser driver of the CSSOM differential and of the interface probe (tools/oracle/css_cssom_diff.py, tools/oracle/css_cssom_idl_probe.py).
//
//   cssom_driver.mjs chromium|firefox      read documents on standard input, write one answer a line
//
// A document is a JSON object. {"probe": [[interface, member, kind], ...]} asks which of the members the browser has: the answer is {"p": [true|false, ...]} (the interface is a
// property of the window, the member a property of its prototype, of the interface object for a constant or a namespace member, or of an instance for a member of a mixin or of
// `Window`). {"ops": [[op, ...], ...]} is a sequence of CSSOM operations on a document of its own (css_cssom_gen.py says what the ops are); the answer is {"r": [...], "o": [...]},
// one result of each op and the observations after the last. Nothing is evaluated in the page but the two functions below, constants of this file: the documents are data. The first
// line of the output is `#` and a JSON object that names the engine, the browser's version and the image. A document that does not answer in time restarts the browser and is answered
// with the error "hang".

import { execFileSync, spawn } from 'node:child_process';
import { readFileSync } from 'node:fs';
import { createRequire } from 'node:module';
import { createInterface } from 'node:readline';

const require = createRequire('/opt/cssprop/package.json');
const WebSocket = require('ws');

const TIMEOUT_MS = Number(process.env.CSSSTYLE_TIMEOUT_MS || 60000);

// A blank document in standards mode, to start the session in.
const PAGE = 'data:text/html,%3C!doctype%20html%3E%3Ctitle%3Et%3C%2Ftitle%3E';

// The function that answers a probe: which of the interface members the browser has.
const PROBE = `(json) => {
  const doc = JSON.parse(json);
  const out = [];
  const instance = { DocumentOrShadowRoot: () => document, LinkStyle: () => document.createElement('style'), ElementCSSInlineStyle: () => document.createElement('div'), Window: () => window };
  for (const [iface, member, kind] of doc.probe) {
    let has = false;
    try {
      if (iface === 'CSS') {
        has = member in CSS;
      } else if (iface in instance) {
        has = member in instance[iface]();
      } else {
        const ctor = window[iface];
        has = !!ctor && (member === 'constructor' ? typeof ctor === 'function' : (kind === 'const' ? member in ctor : member in ctor.prototype));
        if (!has && ctor && (kind === 'key')) {
          has = true;   // a dictionary has no object: it is "had" when its users are
        }
      }
    } catch (x) {
      has = false;
    }
    out.push(has);
  }
  return JSON.stringify({ p: out });
}`;

// The function that answers a sequence of CSSOM operations (see css_cssom_ours.cpp for the list and css_cssom_gen.py for the population).
const OPS = `async (json) => {
  const doc = JSON.parse(json);
  const NULL = '\\u0001null';
  // Firefox shares the rules of <style> elements with the same text, across documents of this page too: a comment makes each text its own (a comment is not part of any rule)
  window.__n = (window.__n || 0) + 1;
  let made = 0;
  const uniq = () => ' /* ' + window.__n + '.' + (made++) + ' */';
  for (const e of Array.from(document.head.querySelectorAll('style'))) {
    e.remove();
  }
  document.body.innerHTML = '';
  try {
    document.adoptedStyleSheets = [];
  } catch (x) { /* an engine without adopted style sheets */ }
  // A document with a second one (the op D2: an iframe of the page, 640 by 400 where the page is 1280 by 800) runs an op in it when the op's first argument is "@2". The sheets
  // are numbered together, in the order they were made; the current sheet is a document's own.
  const sheets = [];
  const contexts = [{ win: window, doc: document, sheet: null, shadow: null }];
  let cx = contexts[0];
  const find = (path) => {
    if (path === '') {
      return cx.sheet;
    }
    let list = cx.sheet.cssRules;
    let rule = null;
    for (const i of path.split('.')) {
      rule = list[Number(i)];
      if (!rule) {
        return null;
      }
      list = rule.cssRules;
    }
    return rule;
  };
  const str = (v) => (v === null ? NULL : String(v));
  const results = [];
  for (const raw of doc.ops) {
    let r = 'ok';
    try {
      const second = raw[1] === '@2';
      const op = second ? [raw[0]].concat(raw.slice(2)) : raw;
      if (second && !contexts[1]) {
        throw new TypeError('no second document');
      }
      cx = contexts[second ? 1 : 0];
      const k = op[0];
      if (k === 'D2') {
        if (!contexts[1]) {
          const f = document.createElement('iframe');
          f.style.cssText = 'width:640px;height:400px;border:0;display:block';
          await new Promise((resolve) => {
            f.onload = resolve;
            f.srcdoc = '<!doctype html><title>2</title>';
            document.body.appendChild(f);
          });
          contexts.push({ win: f.contentWindow, doc: f.contentDocument, sheet: null, shadow: null });
        }
      } else if (k === 'S') {
        const e = cx.doc.createElement('style');
        e.textContent = op[1] + uniq();
        cx.doc.head.appendChild(e);
        cx.sheet = e.sheet;
        sheets.push(cx.sheet);
      } else if (k === 'C') {
        cx.sheet = new cx.win.CSSStyleSheet();
        sheets.push(cx.sheet);
      } else if (k === 'U') {
        if (sheets[Number(op[1])]) {
          cx.sheet = sheets[Number(op[1])];
        }
      } else if (k === 'R') {
        cx.sheet.replaceSync(op[1]);
      } else if (k === 'DIS') {
        cx.sheet.disabled = op[1] === '1';
      } else if (k === 'AD' || k === 'ADS') {
        const list = op[1] === '' ? [] : op[1].split(',').map((i) => sheets[Number(i)]).filter((x) => x);
        if (k === 'ADS' && !cx.shadow) {
          throw new TypeError('no shadow root');
        }
        (k === 'AD' ? cx.doc : cx.shadow).adoptedStyleSheets = list;
      } else if (k === 'RA') {
        await cx.sheet.replace(op[1]);
      } else if (k === 'SH') {
        const host = cx.doc.createElement('div');
        host.style.display = 'none';
        cx.doc.body.appendChild(host);
        cx.shadow = host.attachShadow({ mode: 'open' });
      } else if (k === 'H') {
        const e = cx.doc.createElement('style');
        e.textContent = op[1] + uniq();
        cx.doc.head.appendChild(e);
        cx.sheet = e.sheet;
        sheets.push(cx.sheet);
        cx.doc.body.innerHTML = '<div style="display:none">' + op[2] + '</div>';
      } else if (k === 'GC') {
        const el = cx.doc.querySelector(op[1]);
        if (!el) {
          throw new TypeError('no such element');
        }
        r = cx.win.getComputedStyle(el).getPropertyValue(op[2]);
      } else if (k === 'MM') {
        const m = cx.win.matchMedia(op[1]);
        r = m.media + '|' + m.matches;
      } else {
        const t = find(op[1]);
        if (t === null || t === undefined) {
          throw new TypeError('no such object');
        }
        if (k === 'I') {
          if (op[2] === null) {
            t.insertRule(op[3]);
          } else {
            t.insertRule(op[3], op[2]);
          }
        } else if (k === 'D') {
          t.deleteRule(op[2]);
        } else if (k === 'X') {
          t.deleteRule(op[2]);
        } else if (k === 'A') {
          t.appendRule(op[2]);
        } else if (k === 'F') {
          const f = t.findRule(op[2]);
          r = f ? f.cssText : NULL;
        } else if (k === 'T') {
          if (op[1] !== '') { t.selectorText = op[2]; }   // on a sheet it would make a property of the object, which a read then finds
        } else if (k === 'K') {
          if (op[1] !== '') { t.keyText = op[2]; }
        } else if (k === 'N') {
          if (op[1] !== '') { t.name = op[2]; }
        } else if (k === 'E') {
          if (op[1] !== '') { t[op[2]] = op[3]; }
        } else if (k === 'Z') {
          if (op[1] !== '') { t.cssText = op[2]; }
        } else if (k === 'P') {
          t.style.setProperty(op[2], op[3], op[4]);
        } else if (k === 'Q') {
          r = t.style.removeProperty(op[2]);
        } else if (k === 'Y') {
          t.style.cssText = op[2];
        } else if (k === 'VS') {
          r = t.style.getPropertyValue(op[2]);
        } else if (k === 'VP') {
          r = t.style.getPropertyPriority(op[2]);
        } else if (k === 'VL') {
          r = String(t.style.length);
        } else if (k === 'M') {
          t.media.mediaText = op[2];
        } else if (k === 'MA') {
          t.media.appendMedium(op[2]);
        } else if (k === 'MD') {
          t.media.deleteMedium(op[2]);
        } else if (k === 'W') {
          const values = op[4] === '' ? [] : op[4].split(',').map(Number);
          t[op[2]].set(op[3], values.length === 1 ? values[0] : values);
        } else if (k === 'V') {
          r = str(t[op[2]]);
        } else {
          r = '?';
        }
      }
    } catch (x) {
      r = x && x.name ? x.name : 'throw';
    }
    results.push(r);
  }
  const state = sheets.map((s) => {
    let rules;
    let media = '';
    let disabled = false;
    try {
      rules = Array.from(s.cssRules).map((x) => x.cssText);
    } catch (x) {
      rules = ['T:' + (x && x.name)];
    }
    try {
      media = s.media.mediaText;
      disabled = s.disabled;
    } catch (x) { /* none */ }
    return { r: rules, m: media, d: disabled };
  });
  return JSON.stringify({ r: results.map((x) => (x === NULL ? null : x)), t: state });
}`;

const ENGINES = {
  chromium: {
    driver: ['/opt/chromedriver/chromedriver', ['--port=9515', '--allowed-ips=127.0.0.1']],
    port: 9515,
    capabilities: (scheme) => ({
      browserName: 'chrome',
      webSocketUrl: true,
      'goog:chromeOptions': {
        binary: '/opt/chrome/chrome',
        args: ['--headless=new', '--no-sandbox', '--disable-gpu', '--disable-dev-shm-usage', '--no-first-run',
          '--disable-extensions', '--disable-background-networking', '--disable-component-update', '--disable-sync',
          '--no-proxy-server', '--host-resolver-rules=MAP * ~NOTFOUND', '--mute-audio'],
      },
    }),
  },
  firefox: {
    driver: ['/opt/geckodriver/geckodriver', ['--port=4444', '--host=127.0.0.1', '--binary=/opt/firefox/firefox']],
    port: 4444,
    capabilities: (scheme) => ({
      browserName: 'firefox',
      webSocketUrl: true,
      'moz:firefoxOptions': {
        binary: '/opt/firefox/firefox',
        args: ['-headless'],
        prefs: {
          'app.update.auto': false,
          'app.update.enabled': false,
          'datareporting.policy.dataSubmissionEnabled': false,
          'browser.shell.checkDefaultBrowser': false,
          'network.proxy.type': 1,
          'network.proxy.http': '127.0.0.1',
          'network.proxy.http_port': 9,
          'network.proxy.ssl': '127.0.0.1',
          'network.proxy.ssl_port': 9,
          'remote.log.level': 'Fatal',
          'layout.css.prefers-color-scheme.content-override': scheme === 'dark' ? 0 : 1,
        },
      },
    }),
  },
};

function fail(message) {
  process.stderr.write(`cssom-driver: ${message}\n`);
  process.exit(2);
}

function sleep(ms) {
  return new Promise((resolve) => setTimeout(resolve, ms));
}

async function http(port, method, path, body) {
  const response = await fetch(`http://127.0.0.1:${port}${path}`, {
    method,
    headers: { 'content-type': 'application/json' },
    body: body === undefined ? undefined : JSON.stringify(body),
    signal: AbortSignal.timeout(TIMEOUT_MS),
  });
  const text = await response.text();
  let json;
  try {
    json = JSON.parse(text);
  } catch {
    throw new Error(`${method} ${path}: ${response.status} ${text.slice(0, 200)}`);
  }
  if (!response.ok) {
    throw new Error(`${method} ${path}: ${response.status} ${JSON.stringify(json).slice(0, 300)}`);
  }
  return json.value;
}

class Session {
  constructor(engine, scheme) {
    this.engine = engine;
    this.scheme = scheme;
    this.spec = ENGINES[engine];
    this.child = null;
    this.ws = null;
    this.id = null;
    this.next = 1;
    this.pending = new Map();
    this.context = null;
    this.info = null;
  }

  async start() {
    const [binary, args] = this.spec.driver;
    this.child = spawn(binary, args, { stdio: ['ignore', 'ignore', 'ignore'] });
    this.child.on('error', (e) => fail(`${binary}: ${e.message}`));
    let ready = false;
    for (let i = 0; i < 100 && !ready; i++) {
      try {
        await http(this.spec.port, 'GET', '/status');
        ready = true;
      } catch {
        await sleep(100);
      }
    }
    if (!ready) {
      fail(`${binary} did not answer on port ${this.spec.port}`);
    }
    const value = await http(this.spec.port, 'POST', '/session', { capabilities: { alwaysMatch: this.spec.capabilities(this.scheme) } });
    this.id = value.sessionId;
    const url = value.capabilities.webSocketUrl;
    if (!url) {
      fail('the session has no BiDi socket (webSocketUrl)');
    }
    this.browserVersion = value.capabilities.browserVersion;
    if (this.engine === 'chromium' && this.scheme === 'dark') {
      // Chromium has no preference for the color scheme of a headless browser; the DevTools protocol, through the vendor driver's own endpoint, emulates it
      await http(this.spec.port, 'POST', `/session/${this.id}/goog/cdp/execute`, {
        cmd: 'Emulation.setEmulatedMedia',
        params: { features: [{ name: 'prefers-color-scheme', value: 'dark' }] },
      });
    }
    this.ws = new WebSocket(url);
    await new Promise((resolve, reject) => {
      this.ws.once('open', resolve);
      this.ws.once('error', reject);
    });
    this.ws.on('message', (data) => {
      let message;
      try {
        message = JSON.parse(data.toString());
      } catch {
        return;
      }
      const waiter = this.pending.get(message.id);
      if (waiter) {
        this.pending.delete(message.id);
        waiter(message);
      }
    });
    const tree = await this.send('browsingContext.getTree', {});
    this.context = tree.contexts[0].context;
    await this.send('browsingContext.setViewport', { context: this.context, viewport: { width: 1280, height: 800 }, devicePixelRatio: 1 });
    await this.send('browsingContext.navigate', { context: this.context, url: PAGE, wait: 'complete' });
    this.info = { ua: '' };
  }

  async viewport(w, h, dpr) {
    await this.send('browsingContext.setViewport', { context: this.context, viewport: { width: w, height: h }, devicePixelRatio: dpr });
  }

  send(method, params) {
    const id = this.next++;
    return new Promise((resolve, reject) => {
      const timer = setTimeout(() => {
        this.pending.delete(id);
        reject(new Error(`${method}: no answer in ${TIMEOUT_MS} ms`));
      }, TIMEOUT_MS);
      this.pending.set(id, (message) => {
        clearTimeout(timer);
        if (message.type === 'error') {
          reject(new Error(`${method}: ${message.error}: ${message.message}`));
        } else {
          resolve(message.result);
        }
      });
      this.ws.send(JSON.stringify({ id, method, params }));
    });
  }

  async call(declaration, args) {
    const result = await this.send('script.callFunction', {
      functionDeclaration: declaration,
      arguments: args,
      awaitPromise: true,
      target: { context: this.context },
      resultOwnership: 'none',
    });
    if (result.type === 'exception') {
      throw new Error(`script: ${JSON.stringify(result.exceptionDetails).slice(0, 300)}`);
    }
    return result.result.value;
  }

  async read(doc) {
    const text = await this.call(doc.probe ? PROBE : OPS, [{ type: 'string', value: JSON.stringify(doc) }]);
    return JSON.parse(text);
  }

  async stop() {
    try {
      this.ws && this.ws.close();
    } catch { /* closing */ }
    try {
      this.id && await http(this.spec.port, 'DELETE', `/session/${this.id}`);
    } catch { /* the browser may already be gone */ }
    if (this.child) {
      this.child.kill('SIGKILL');
      await new Promise((resolve) => this.child.once('exit', resolve));
    }
  }
}

function measured() {
  const run = (binary, re) => {
    const text = execFileSync(binary, ['--version'], { encoding: 'utf8', timeout: 30000, stdio: ['ignore', 'pipe', 'ignore'] });
    const m = re.exec(text);
    if (!m) {
      fail(`${binary} --version said ${JSON.stringify(text.slice(0, 80))}`);
    }
    return m[1];
  };
  const wsVersion = JSON.parse(readFileSync('/opt/cssprop/node_modules/ws/package.json', 'utf8')).version;
  const pins = readFileSync('/opt/cssprop/PINS', 'utf8').trim();
  return [
    `chrome ${run('/opt/chrome/chrome', /^Google Chrome for Testing (\d+(?:\.\d+)+)/)}`,
    `chromedriver ${run('/opt/chromedriver/chromedriver', /^ChromeDriver (\d+(?:\.\d+)+)/)}`,
    `firefox ${run('/opt/firefox/firefox', /^Mozilla Firefox (\d+(?:\.\d+)*)/)}`,
    `geckodriver ${run('/opt/geckodriver/geckodriver', /^geckodriver (\d+(?:\.\d+)+)/)}`,
    `ws ${wsVersion}`,
    `sha256 ${pins}`,
  ].join(', ');
}

function version() {
  const recorded = readFileSync('/opt/cssprop/VERSIONS', 'utf8').trim();
  const pinned = readFileSync('/opt/cssprop/DRIVER_SHA', 'utf8').trim();
  return `${measured()}, ${recorded}; driver ${pinned}`;
}

async function main() {
  const engine = process.argv[2];
  const mode = process.argv[3] || 'light';
  if (!ENGINES[engine]) {
    fail('usage: cssom_driver.mjs chromium|firefox');
  }
  const scheme = mode === 'dark' ? 'dark' : 'light';
  let session = new Session(engine, scheme);
  await session.start();
  const info = session.info;
  const header = { engine, browser: session.browserVersion, scheme, ua: info.ua, env: info, image: version() };
  process.stdout.write('#' + JSON.stringify(header) + '\n');
  const docs = [];
  const rl = createInterface({ input: process.stdin, crlfDelay: Infinity });
  for await (const line of rl) {
    if (line.length) {
      docs.push(JSON.parse(line));
    }
  }
  for (const doc of docs) {
    let answer;
    try {
      answer = await session.read(doc);
    } catch (e) {
      await session.stop();
      session = new Session(engine, scheme);
      await session.start();
      answer = doc.probe ? { p: doc.probe.map(() => null) } : { r: doc.ops.map(() => 'hang'), o: ['hang'] };
    }
    process.stdout.write(JSON.stringify(answer) + '\n');
  }
  await session.stop();
}

main().catch((e) => fail(e.stack || String(e)));
