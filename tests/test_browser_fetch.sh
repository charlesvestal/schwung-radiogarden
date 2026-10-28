#!/usr/bin/env bash
# browser.js's fetching, with QuickJS's std/os stubbed: ids from the API that
# are not ids are dropped, curl gets an argv (no shell) that insists on HTTPS
# and checks certificates, and a fetch is judged by curl's exit status.
set -euo pipefail
cd "$(dirname "$0")/.."
node -e '
const fs = require("fs");
const vm = require("vm");
let src = fs.readFileSync("src/browser.js", "utf8")
  .replace(/^import .*$/mg, "")
  .replace(/^export default /m, "globalThis.__page = ");
src += "\nglobalThis.__t = { placeIdFrom, stationsFrom, curlArgs, fetchDone, cancelFetch, httpGetToFile };\n";

const execs = [], killed = [];
let waitResult = [0, 0], renamed = [];
const os = {
  WNOHANG: 1, SIGTERM: 15,
  exec(argv, opts) { execs.push({ argv, opts }); return 4242; },
  waitpid(pid, flags) { return flags ? waitResult : [pid, 0]; },
  kill(pid, sig) { killed.push([pid, sig]); },
  rename(a, b) { renamed.push([a, b]); return 0; },
  remove() {}, mkdir() {}, stat() { return [null, -2]; },
};
const std = { open() { return null; } };
const ctx = { os, std, console, JSON, Math, Date, String, Number, Array, Object, RegExp, Error };
vm.createContext(ctx);
vm.runInContext(src, ctx);
const t = ctx.__t;
let fails = 0;
const check = (ok, msg) => { if (!ok) { console.log("FAIL: " + msg); fails++; } };

const hit = (url) => ({ hits: { hits: [{ _source: { type: "place", page: { url } } }] } });
check(t.placeIdFrom(hit("/visit/oslo/Ab3_x-9Q")) === "Ab3_x-9Q", "a plain id is accepted");
check(t.placeIdFrom(hit("/visit/oslo/$(reboot)")) === null, "a place id with shell syntax is dropped");
check(t.placeIdFrom(hit("/visit/oslo/a\"b;c")) === null, "a place id with quotes is dropped");
check(t.placeIdFrom({ hits: { hits: [{ _source: { type: "channel", page: { place: { id: "x`id`" } } } }] } }) === null,
  "a channel hit place id with backticks is dropped");
const st = t.stationsFrom({ data: { content: [{ items: [
  { page: { url: "/listen/good/Ok_12", title: "Good" } },
  { page: { url: "/listen/bad/$(x)", title: "Bad" } },
] }] } });
check(st.length === 1 && st[0].streamUrl.endsWith("/listen/Ok_12/channel.mp3"), "station ids are filtered");

const a = t.curlArgs("https://radio.garden/api/x", "/out.part");
check(a[0] === "/data/UserData/schwung/bin/curl", "runs the bundled curl by path");
check(!a.includes("-k") && !a.includes("--insecure"), "never skips certificate checks");
const after = (flag) => a[a.indexOf(flag) + 1];
check(after("--proto") === "=https" && after("--proto-redir") === "=https", "HTTPS only, redirects too");
check(after("--cacert") === "/etc/ssl/certs/ca-certificates.crt", "checks against the system CA bundle");
check(a.includes("--max-filesize") && a.includes("--max-time"), "bounded in size and time");
check(a[a.length - 1] === "https://radio.garden/api/x", "the URL is one argv entry");

t.httpGetToFile("https://radio.garden/api/x", "/c/f.json");
const e = execs[execs.length - 1];
check(e.argv[0] === "/data/UserData/schwung/bin/curl" && e.opts.usePath === false && e.opts.block === false,
  "background fetch execs curl directly, no shell");
check(!execs.some((x) => x.argv[0] === "/bin/sh" || x.argv[0] === "sh"), "nothing goes through a shell");

const f = { pid: 7, path: "/c/f.json" };
waitResult = [0, 0];
check(t.fetchDone(f) === "running", "a running curl is running");
waitResult = [7, 22 << 8];
check(t.fetchDone({ pid: 7, path: "/c/f.json" }) === "failed", "a curl that exits 22 failed");
waitResult = [7, 0];
renamed = [];
check(t.fetchDone({ pid: 7, path: "/c/f.json" }) === "done" && renamed[0][0] === "/c/f.json.part",
  "a curl that exits 0 is done and its .part becomes the answer");
const g = { pid: 9 };
t.cancelFetch(g);
check(killed.length === 1 && killed[0][0] === 9 && g.pid === -1, "cancel kills and reaps curl");

if (fails) process.exit(1);
console.log("PASS: browser fetch");
'
