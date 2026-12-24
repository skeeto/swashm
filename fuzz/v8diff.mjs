// v8diff.mjs: swashm against V8 on smith's modules (§9.5)
//
//   $ node fuzz/v8diff.mjs [-v] [-o DIR] V8DIFF FIRST COUNT
//   $ node fuzz/v8diff.mjs --probe
//
// Starts V8DIFF (fuzz/v8diff.cpp, which says how the modules are made and
// what is compared), which makes COUNT modules from the seeds FIRST and
// up, runs each in swashm and writes it with what came of it. Does the
// same here, and compares every outcome, result, global, table and
// memory, and for a trap its kind, function and offset. Prints each
// difference and a summary; -v prints all that is compared, and -o writes
// the modules of each difference to DIR: SEED.wasm, SEED.host.wasm,
// SEED.driver.wasm and SEED.maker.wasm if there is one. V8's own flags go
// before the script: --single-threaded is no slower and leaves the other
// cores alone, and --no-liftoff compares with its optimizing compiler,
// which has a fault of its own (§9.5).
//
// Exits 0 if all agree, 1 if any differ, and 2 for trouble: bad usage,
// anything out of V8 that this script doesn't know, which it never passes
// over, or an early end of V8DIFF, which may well be swashm's fault. Then
// it has compared the modules before that and says at which seed it was.
//
// --probe exits 0 if this node's V8 has every feature the modules use,
// else 1: for CMake.
//
// Every call of every module is compared. Running out of fuel, stack or
// memory is a difference too: no module comes near its limits, unless
// swashm loops, recurses or refuses memory where it should not. What is
// left out, and nothing else is:
//   - Which trap, where V8 has one message for two of swashm's kinds and
//     the instruction doesn't tell: see traps. And orders has the
//     instructions with two reasons to trap at once, of which each engine
//     may name its own.
//   - Where a throw_ref of null was, or the call of a host function that
//     trapped, in V8's optimizing compiler: see optimized.
//   - Which of its own tags a module threw, and with what, when the start
//     function's exception ended the instantiation: a failed instance
//     exports nothing, so JavaScript can't get at the tag. Of an imported
//     one the tag and the values are compared.
//   - Which of the host's references an anyref is, where swashm keeps it
//     in a box (§11.8), which its host can't open. As an externref it is
//     compared.
//   - Relaxed SIMD, where V8 takes what the machine gives. On arm64 that
//     is what swashm defines, for the operations v8diff.cpp leaves in;
//     elsewhere the modules have none.
//   - Fuel, with what a collection costs, and what a heap holds: V8 tells
//     neither.
//
// This is free and unencumbered software released into the public domain.
import {spawn} from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import {setFlagsFromString} from 'node:v8';

const MAXREENTER = 16;              // v8diff.cpp's

// swashm's trap for V8's one message on nulls, by the opcode
function nulltrap(op) {
  return op === 0xd4                    ? ['nullref']       // ref.as_non_null
       : op === 0x14 || op === 0x15     ? ['nullfunc']      // call_ref
       : op >= 0xfb02 && op <= 0xfb05   ? ['nullstruct']
       : op >= 0xfb0b && op <= 0xfb13   ? ['nullarray']
       : op === 0xfb1d || op === 0xfb1e ? ['nulli31'] : [];
}

// The same for one on tables: call_indirect has a trap of its own
function tabletrap(op) {
  return op === 0x11 || op === 0x13 ? ['undefined'] : ['table'];
}

// V8's trap messages, and the names (v8diff.cpp's trapname) of swashm's
// traps that each stands for: any of them, or by the opcode
const traps = {
  'unreachable':                              ['unreachable'],
  'memory access out of bounds':              ['memory'],
  'table index is out of bounds':             tabletrap,
  'divide by zero':                           ['divzero'],
  'remainder by zero':                        ['divzero'],
  'divide result unrepresentable':            ['overflow'],
  'float unrepresentable in integer range':   ['overflow', 'conversion'],
  'null function':                            ['uninitialized'],
  'function signature mismatch':              ['signature', 'uninitialized'],
  'null function or function signature mismatch':
                                              ['signature', 'uninitialized'],
  'dereferencing a null pointer':             nulltrap,
  'illegal cast':                             ['cast'],
  'rethrowing null value':                    ['nullexn'],
  'array element access out of bounds':       ['array'],
  // swashm names a segment's overrun as the reference interpreter does
  'data segment out of bounds':               ['memory'],
  'element segment out of bounds':            ['table'],
};

// Instructions with two reasons to trap at once, of which V8 looks for
// one before the other that swashm finds: V8's message, swashm's trap,
// and the one opcode for which the two may differ
const orders = [
  // array.copy: the destination's bounds, before a null source
  ['array element access out of bounds', 'nullarray', 0xfb11],
  // array.init_data and array.init_elem: the segment's bounds, before the
  // array's (the first, for an offset of 2^30 or more)
  ['data segment out of bounds',         'array',     0xfb12],
  ['element segment out of bounds',      'array',     0xfb13],
  // array.new_data and array.new_elem: V8's own limit for any array, before
  // the segment's bounds, which are always less
  ['requested new array is too large',   'memory',    0xfb09],
  ['requested new array is too large',   'table',     0xfb0a],
];

// The messages of an instantiation's active segments, likewise
const segments = [
  [/^data segment \d+ is out of bounds/, ['memory']],
  [/^table index is out of bounds/,      ['table']],
];

class Trouble extends Error {}      // exit status 2
class Difference extends Error {}

// A Wasm frame in a stack: the module's name, which the host module and
// the driver have, the function and the offset
const frame = new RegExp('wasm://wasm/(?:(\\w+)-)?[0-9a-f]+:' +
                         'wasm-function\\[(\\d+)\\]:0x([0-9a-f]+)', 'g');

// Where a trap was, in v8diff.cpp's words (sayend): the function and the
// offset in smith's module, or for a host function's those of its call.
// Nothing for a trap outside of functions, nor where the driver's call
// became the host function's, by a tail call.
function place(stack, hosttrapped) {
  const at = [...stack.matchAll(frame)][hosttrapped ? 1 : 0];
  return at && !at[1] ? ` ${at[2]} ${at[3]}` : '';
}

// What came of code that threw e: a text for it, and for a trap also the
// kinds it may be in swashm (traps', or none for one of orders'), V8's
// message, and its place.
function ending(e, hosttrapped) {
  if (e instanceof WebAssembly.Exception) {
    return {text: 'throw'};         // the driver or the host module has more
  } else if (e instanceof WebAssembly.RuntimeError) {
    const at      = place(e.stack, hosttrapped);
    const message = e.message.replace(/^WebAssembly\.Instance\(\): /, '');
    const segment = message !== e.message &&
                    segments.find(([re]) => re.test(message));
    const kinds   = hosttrapped ? ['host'] : segment ? segment[1]
                  : Object.hasOwn(traps, message) ? traps[message] : null;
    if (kinds || orders.some(([m]) => m === message)) {
      const text = `trap: ${hosttrapped ? 'the host' : message},${at}`;
      return {text, trap: true, kinds: kinds ?? [], message, at};
    }
  }
  throw new Trouble(`V8 threw what this script doesn't know: ${e}`);
}

// V8 has two compilers. The optimizing one gives a throw_ref of null, and a
// call in a try_table, the place of some instruction before it, even in
// another function. So it runs alone, with this flag, or never. The other
// two are for that: without the first it takes over the functions that have
// run enough, and without the second all of them, in the background.
const optimized = process.execArgv.includes('--no-liftoff');
if (!optimized) {
  setFlagsFromString('--no-wasm-dynamic-tiering');
  setFlagsFromString('--no-wasm-tier-up');
}

// Whether V8's outcome is swashm's, the words want, for the module wasm
function agree(want, got, wasm) {
  if (!got.trap) {
    return want === got.text;
  }
  const [, kind, at] = /^trap (\w+)(.*)/.exec(want) ?? [];
  const i      = parseInt(at?.split(' ')[2], 16);
  const op     = wasm[i] === 0xfb ? 0xfb00 | wasm[i+1] : wasm[i];
  const kinds  = typeof got.kinds === 'function' ? got.kinds(op) : got.kinds;
  const others = orders.filter(o => o[0] === got.message && o[2] === op)
                       .map(o => o[1]);
  const lost   = optimized && ['host', 'nullexn'].includes(kind);
  return [...kinds, ...others].includes(kind) && (at === got.at || lost);
}

// Two lines on how two texts differ, from just before the first word that
// does
function contrast(want, got) {
  const a = want.split(' ');
  const b = got.split(' ');
  let   i = a.findIndex((w, k) => w !== b[k]);
  i = i < 0 ? a.length : i;
  const from  = Math.max(0, i-3);
  const shown = w => (from ? '... ' : '') + w.slice(from, i+12).join(' ') +
                     (w.length > i+12 ? ' ...' : '');
  return `\n  swashm ${shown(a)}\n  V8     ${shown(b)}`;
}

// v8diff.cpp's saymemory
function memorywords(memory) {
  const w = new Uint32Array(memory.buffer);
  let   h = 0x811c9dc5 | 0;
  for (let i = 0; i < w.length; i++) {
    const x = w[i];
    if (x) {
      h  = Math.imul(h ^ i, 0x01000193);
      h  = Math.imul(h ^ x, 0x01000193);
      h ^= h >>> 15;
    }
  }
  return ` mem ${w.length >>> 14} ${(h >>> 0).toString(16)}`;
}

function memories(exports) {
  return Object.values(exports).filter(x => x instanceof WebAssembly.Memory)
               .map(memorywords).join('');
}

// Compiled modules by their bytes in base64, to keep: the peer, and the
// host modules, most of which are alike. The oldest makes room.
const kept = new Map();
function compile(base64, keep) {
  let m = kept.get(base64);
  if (!m) {
    m = new WebAssembly.Module(Buffer.from(base64, 'base64'));
    if (keep) {
      kept.set(base64, m);
      if (kept.size > 256) {
        kept.delete(kept.keys().next().value);
      }
    }
  }
  return m;
}

const hostrefs = Array.from({length: 10}, (_, id) => ({id}));
const hostids  = new Map(hostrefs.map((x, id) => [x, id]));

// The driver's words (v8diff.cpp's NUM_*, SAY_*)
const nums  = ['i32', 'i64', 'f32', 'f64', 'fold', 'tag', 'size', 'v128', ''];
const TAG   = 5;
const marks = ['ok', 'throw', ' null', ' deep', ' unknown'];

// A record's module in V8, with its host module, peer and driver
class Run {
  words       = '';                 // the driver's, since the call began
  funcs       = new Map();          // functions' numbers (funcnumber)
  nimports    = 0;
  hosttrapped = false;
  depth       = 0;                  // of the calls through reenter
  driver      = null;               // once the module is instantiated
  init        = {text: 'ok'};       // how that went

  constructor(rec, peer) {
    const m       = compile(rec.wasm);
    const imports = WebAssembly.Module.imports(m);
    let   thrown;                   // by the start function
    const js      = {
      num:  (v, kind) => {
        v = kind === TAG ? v : BigInt.asUintN(64, v).toString(16);
        this.words += nums[kind] ? ` ${nums[kind]} ${v}` : ` ${v}`;
      },
      func: f => {
        this.words += f ? ` func ${this.funcnumber(f)}` : ' null';
      },
      ref:  (x, any) => {           // an externref, that was an anyref
        const id = hostids.get(x);
        this.words += x === null ? ' null'
                    : typeof x === 'number' ? ` i31 ${x}`
                    : id === undefined ? ' object'
                    : ` host ${any && id & 1 ? 'box' : id}`;
      },
      mark:    k => { this.words += marks[k]; },
      host:    k => hostrefs[k],
      trap:    () => { this.hosttrapped = true; },
      reenter: x => this.reenter(x),
      grow:    x => this.driver ? this.driver.grow(x) : -1,
      raise:   () => { throw thrown; },
    };
    this.host = new WebAssembly.Instance(compile(rec.host, true), {js})
                               .exports;
    const from = {host: this.host};
    if (imports.some(x => x.module === 'peer')) {
      from.peer = new WebAssembly.Instance(compile(peer, true)).exports;
    }
    imports.filter(x => x.kind === 'function').forEach((x, i) => {
      this.funcs.set(from[x.module][x.name], 1000 + i);
      this.nimports++;
    });
    try {
      this.smith = new WebAssembly.Instance(m, from).exports;
    } catch (e) {
      if (e instanceof WebAssembly.LinkError) {
        throw e;
      }
      this.init = ending(e, this.hosttrapped);
      if (e instanceof WebAssembly.Exception) {
        thrown = e;
        this.host.thrown();
        this.init.text += this.words;
      }
      return;
    }
    Object.values(this.smith).filter(x => typeof x === 'function')
          .forEach((f, i) => this.funcs.set(f, i));
    const uses = {js, host: this.host, smith: this.smith};
    if (rec.maker) {
      uses.maker = new WebAssembly.Instance(compile(rec.maker), uses).exports;
    }
    this.driver = new WebAssembly.Instance(compile(rec.driver), uses).exports;
  }

  // A function's number, v8diff.cpp's funcnumber: its index among the
  // exports, functions first, or 1000 and an import's. An instance that
  // failed exports none, but a function's name is its index in the module.
  funcnumber(f) {
    return this.funcs.get(f) ?? Number(f.name) - this.nimports;
  }

  // The host function that calls the module: -1 from a start function,
  // before there is a driver to do it, or too deep, as in v8diff.cpp
  reenter(x) {
    if (!this.driver || this.depth === MAXREENTER) {
      return -1;
    }
    this.depth++;
    try {
      return this.driver.reenter(x);
    } finally {
      this.depth--;
    }
  }

  // What comes of an export of the driver's
  tell(name) {
    this.words       = '';
    this.hosttrapped = false;
    try {
      this.driver[name]();
    } catch (e) {
      return ending(e, this.hosttrapped);
    }
    return {text: this.words};
  }

  state() {
    return {
      text: this.driver ? this.tell('state').text + memories(this.smith)
                        : memories(this.host),
    };
  }
}

class Summary {
  modules     = 0;
  failed      = 0;                  // modules that failed to instantiate
  calls       = {ok: 0, trap: 0, throw: 0};     // the others', by outcome
  differences = 0;                  // modules that differ
}

// Do in V8 what a record's runs did in swashm, and compare: throws a
// Difference at the first.
function compare(rec, peer, sum, verbose) {
  const wasm = Buffer.from(rec.wasm, 'base64');
  sum.modules++;

  // One step: act gives V8's outcome, and words a run's
  const step = (what, words, act) => {
    for (const run of rec.runs) {
      const want = words(run);
      if (/^(fuel|stack|memory)$/.test(want)) {
        throw new Difference(`${what} (${run.mode}): swashm runs out of ` +
                             `${want}, and V8 is not asked: it may hang`);
      }
    }
    const got = act();
    for (const run of rec.runs) {
      const want = words(run);
      if (verbose) {
        console.log(`${rec.seed} (${run.mode}) ${what}: ${want}`);
      }
      if (!agree(want, got, wasm)) {
        throw new Difference(`${what} (${run.mode}):` +
                             contrast(want, got.text));
      }
    }
  };

  let v8;
  step('instantiation', r => r.init, () => {
    try {
      v8 = new Run(rec, peer);
    } catch (e) {
      if (e instanceof WebAssembly.CompileError ||
          e instanceof WebAssembly.LinkError) {
        throw new Difference(`V8 refuses it: ${e.message}`);
      }
      throw e;
    }
    return v8.init;
  });
  if (v8.driver) {
    rec.plan.forEach((f, i) => {
      step(`call ${i}, f${f}`, r => r.calls[i], () => v8.tell(`c${i}`));
      sum.calls[/^\w+/.exec(rec.runs[0].calls[i])[0]]++;
    });
  } else {
    sum.failed++;
  }
  step('state', r => r.state, () => v8.state());
}

function probe() {
  // In text, less its names:
  //   (type $s (struct (field i8)))
  //   (type $v (func))  (type $r (func (result i32)))
  //   (table i64 0 funcref)  (memory i64 0)  (memory 0)  (tag $t)
  //   (global i32 (i32.add (i32.const 1) (i32.const 1)))
  //   (func (export "f") (result i32) (local exnref nullexnref)
  //     (block $h
  //       (try_table (catch $t $h)
  //         (drop (struct.new $s (i32.const 1)))
  //         (local.set 0 (local.get 1))
  //         (throw $t)))
  //     (return_call $g))
  //   (func $g (result i32) (i32.const 42))
  const wasm = new Uint8Array([
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0c, 0x03, 0x5f,
    0x01, 0x78, 0x00, 0x60, 0x00, 0x00, 0x60, 0x00, 0x01, 0x7f, 0x03, 0x03,
    0x02, 0x02, 0x02, 0x04, 0x04, 0x01, 0x70, 0x04, 0x00, 0x05, 0x05, 0x02,
    0x04, 0x00, 0x00, 0x00, 0x0d, 0x03, 0x01, 0x00, 0x01, 0x06, 0x09, 0x01,
    0x7f, 0x00, 0x41, 0x01, 0x41, 0x01, 0x6a, 0x0b, 0x07, 0x05, 0x01, 0x01,
    0x66, 0x00, 0x00, 0x0a, 0x25, 0x02, 0x1e, 0x02, 0x01, 0x69, 0x01, 0x74,
    0x02, 0x40, 0x1f, 0x40, 0x01, 0x00, 0x00, 0x00, 0x41, 0x01, 0xfb, 0x00,
    0x00, 0x1a, 0x20, 0x01, 0x21, 0x00, 0x08, 0x00, 0x0b, 0x0b, 0x12, 0x01,
    0x0b, 0x04, 0x00, 0x41, 0x2a, 0x0b,
  ]);
  let ok = WebAssembly.validate(wasm);
  if (ok) {
    const m = new WebAssembly.Module(wasm);
    ok = new WebAssembly.Instance(m).exports.f() === 42;
  }
  console.log(`V8 ${process.versions.v8} ` + (ok ? 'has' : 'lacks part of') +
              ' Wasm 3.0');
  return ok ? 0 : 1;
}

function save(dir, rec) {
  for (const [k, ext] of [['wasm', ''], ['host', '.host'],
                          ['maker', '.maker'], ['driver', '.driver']]) {
    if (rec[k]) {
      fs.writeFileSync(path.join(dir, `${rec.seed}${ext}.wasm`),
                       Buffer.from(rec[k], 'base64'));
    }
  }
}

async function main(argv) {
  let verbose = false;
  let dir     = null;
  if (argv.length === 1 && argv[0] === '--probe') {
    return probe();
  }
  for (; argv[0] === '-v' || argv[0] === '-o'; argv.shift()) {
    if (argv[0] === '-v') {
      verbose = true;
    } else {
      argv.shift();
      dir = argv[0];
    }
  }
  if (argv.length !== 3 || argv[0].startsWith('-')) {
    throw new Trouble('usage: v8diff.mjs [-v] [-o DIR] V8DIFF FIRST COUNT');
  }

  const [exe, first, count] = argv;
  const relaxed = process.arch === 'arm64' ? ['-r'] : [];
  const child   = spawn(exe, [...relaxed, first, count],
                        {stdio: ['ignore', 'pipe', 'inherit']});
  const ended   = new Promise(resolve => {
    child.on('error', e => resolve(e.message));
    child.on('close', (code, signal) => resolve(signal ?? code));
  });

  const sum = new Summary();
  let   peer;                       // the first line's
  const line = text => {
    const rec = JSON.parse(text);
    if (peer === undefined) {
      peer = rec.peer;
      return;
    }
    try {
      compare(rec, peer, sum, verbose);
    } catch (e) {
      if (dir) {
        save(dir, rec);
      }
      console.log(`seed ${rec.seed}: ${e.message}`);
      if (!(e instanceof Difference)) {
        throw e;
      }
      sum.differences++;
    }
  };
  let rest = [];
  for await (const chunk of child.stdout) {
    let beg = 0;
    for (let end; (end = chunk.indexOf(10, beg)) >= 0; beg = end+1) {
      rest.push(chunk.subarray(beg, end));
      line(Buffer.concat(rest).toString('latin1'));
      rest = [];
    }
    rest.push(chunk.subarray(beg));
  }
  const status = await ended;

  const {ok, trap, throw: thrown} = sum.calls;
  console.log(`v8diff: seeds ${first} +${count}, V8 ${process.versions.v8}: ` +
              `${sum.differences} modules differ of ${sum.modules}, ` +
              `${sum.failed} failed to instantiate, and their ` +
              `${ok+trap+thrown} calls: ${ok} ok, ${trap} trap, ` +
              `${thrown} throw`);
  if (status !== 0) {
    const at = peer && sum.modules < count          // the module it was at
      ? ` at seed ${BigInt(first) + BigInt(sum.modules)}` : '';
    throw new Trouble(`${exe} ended with ${status}${at}`);
  } else if (sum.modules !== Number(count)) {
    throw new Trouble(`${exe} made ${sum.modules} modules`);
  }
  return sum.differences ? 1 : 0;
}

try {
  Error.stackTraceLimit = 2;        // enough for where a trap was
  process.exitCode = await main(process.argv.slice(2));
} catch (e) {
  console.error(`v8diff: ${e instanceof Trouble ? e.message : e.stack}`);
  process.exitCode = 2;
}
