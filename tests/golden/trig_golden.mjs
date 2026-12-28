// Generator for tests/js_math_golden.h. Node on macOS arm64 matches js_math.cpp bit for bit (see its
// header on FMA contraction). From the repo root: node tests/golden/trig_golden.mjs > tests/js_math_golden.h
const N = 3072;
const f = new Float64Array(1), u = new BigUint64Array(f.buffer);
const hex = (x) => { f[0] = x; return u[0].toString(16).padStart(16, '0'); };
const rows = [];
for (let i = 0; i < N; i++) {
  const k = i % 4;
  const x = k === 0 ? i * (2 * Math.PI / N)
    : k === 1 ? (i - 1536) * 0.000390625 * 3.7
    : k === 2 ? (i - 1536) * 1234.56789
    : (i - 1536) * 98765432.1;
  const ay = (i % 97 - 48) * 0.37 + (i % 3) * 0.001, ax = (i % 89 - 44) * 0.53;
  rows.push(hex(Math.sin(x)) + hex(Math.cos(x)) + hex(Math.atan2(ay, ax)));
}
const out = [];
out.push('#pragma once');
out.push('// Math.sin(x), Math.cos(x) and Math.atan2(ay, ax) from Node ' + process.version + ' (V8 ' + process.versions.v8 + ', ' + process.platform + ' ' + process.arch + ')');
out.push('// for the 3072 inputs defined in js_math_test.cpp, as 3 x 16 hex digits per row.');
out.push('// Generated once with a scratch node script that evaluates the same input formulas.');
out.push('inline constexpr int JS_TRIG_GOLDEN_COUNT = ' + N + ';');
out.push('inline constexpr const char* JS_TRIG_GOLDEN[JS_TRIG_GOLDEN_COUNT] = {');
for (let i = 0; i < N; i += 2) out.push('    "' + rows[i] + '", "' + rows[i + 1] + '",');
out.push('};');
console.log(out.join('\n'));
