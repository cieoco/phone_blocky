// Offline only: no browser, fetch, WebSocket, or board access.
//
// Validates the built-in examples in data/examples/ against the REAL block definitions
// (data/appBlock.js) and the REAL translators (appIr.js / appJson.js / app.js):
//   1. every block type exists and has a translator
//   2. every field / value-input / statement-input name is one the block actually has
//   3. every dropdown field value is one of the block's legal options
//   4. every value input is filled (the translators throw on empty slots at runtime)
//   5. the whole example really turns into a valid PROG JSON (setup + loop, depth <= 8)
// Hand-written XML is the only practical way to author examples, and a broken example is
// worse than no example, so this has to be checkable without a board.
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const assert = require('node:assert/strict');
const root = path.resolve(__dirname, '..');
const read = p => fs.readFileSync(path.join(root, p), 'utf8');
const EX_DIR = 'data/examples';

// The example XML/index.json are generated from tools/examples_src/; hand edits must fail here.
require('node:child_process').execFileSync(process.execPath,
    [path.join(root, 'tools', 'gen_examples.cjs'), '--check'], {stdio: 'inherit'});

// ---------------------------------------------------------------------------
// 1. What fields and inputs does each block really have?
//    Run every block's init() against a recorder instead of a browser Blockly.
// ---------------------------------------------------------------------------
function collectBlockSpecs() {
    const Blockly = {
        Blocks: {},
        Msg: {},
        ALIGN_LEFT: 0, ALIGN_CENTRE: 1, ALIGN_RIGHT: 2,
        FieldTextInput: class { constructor(v) { this.value = v; } },
        FieldNumber: class { constructor(v) { this.value = v; } },
        FieldCheckbox: class { constructor(v) { this.value = v; } },
        FieldVariable: class { constructor(v) { this.value = v; } },
        FieldLabel: class { constructor(v) { this.value = v; } },
        // Only dropdowns constrain the legal values, so only they report them.
        FieldDropdown: class { constructor(opts) { this.options = opts.map(o => o[1]); } }
    };
    vm.runInNewContext(read('data/appBlock.js'), {Blockly, console}, {filename: 'appBlock.js'});

    const specs = {};
    for (const [type, def] of Object.entries(Blockly.Blocks)) {
        const spec = {fields: {}, valueInputs: new Set(), statementInputs: new Set()};
        const input = () => {
            const base = {
                appendField(field, name) {
                    if (name) spec.fields[name] = field && field.options ? field.options : null;
                    return proxy;
                }
            };
            // Anything else chained on an input (setCheck / setAlign / …) returns the input itself,
            // so the chain in appBlock.js keeps working however long it is.
            const proxy = new Proxy(base, {get: (t, k) => (k in t ? t[k] : () => proxy)});
            return proxy;
        };
        const base = {
            appendDummyInput: () => input(),
            appendValueInput: n => { spec.valueInputs.add(n); return input(); },
            appendStatementInput: n => { spec.statementInputs.add(n); return input(); }
        };
        // Everything else a block's init() may call (setColour, setTooltip, mutators, …) is a no-op.
        const block = new Proxy(base, {get: (t, k) => (k in t ? t[k] : () => block)});
        def.init.call(block);
        specs[type] = spec;
    }
    return specs;
}

// Blocks that come from Blockly core, not appBlock.js. Examples may use them, but their
// field/input names can't be recorded here, so they're listed explicitly.
const CORE_BLOCKS = {
    procedures_defnoreturn: {fields: {NAME: null}, valueInputs: new Set(), statementInputs: new Set(['STACK'])},
    procedures_callnoreturn: {fields: {}, valueInputs: new Set(), valueInputPattern: /^ARG[0-9]+$/, statementInputs: new Set()},
    variables_get: {fields: {VAR: null}, valueInputs: new Set(), statementInputs: new Set()},
    variables_set: {fields: {VAR: null}, valueInputs: new Set(['VALUE']), statementInputs: new Set()},
    math_change: {fields: {VAR: null}, valueInputs: new Set(['DELTA']), statementInputs: new Set()}
};

// ---------------------------------------------------------------------------
// 2. Minimal XML parser — node has none built in, and the repo has no dependencies.
//    Only the subset we author by hand: tags, quoted attributes, text, comments.
// ---------------------------------------------------------------------------
function parseXml(text, file) {
    const TAG = /<!--[\s\S]*?-->|<\?[\s\S]*?\?>|<(\/?)([A-Za-z_][\w.:-]*)((?:\s+[\w:.-]+\s*=\s*"[^"]*")*)\s*(\/?)>/g;
    const unescape = s => s.replace(/&lt;/g, '<').replace(/&gt;/g, '>')
        .replace(/&quot;/g, '"').replace(/&apos;/g, "'").replace(/&amp;/g, '&');
    const rootNode = {tag: '#root', attrs: {}, children: [], text: ''};
    const stack = [rootNode];
    let last = 0;
    for (let m; (m = TAG.exec(text));) {
        const [whole, closing, tag, attrText, selfClosing] = m;
        const chunk = text.slice(last, m.index);
        if (chunk.trim()) stack[stack.length - 1].text += unescape(chunk);
        last = m.index + whole.length;
        if (whole.startsWith('<!--') || whole.startsWith('<?')) continue;
        if (closing) {
            const open = stack.pop();
            assert.ok(open && open.tag === tag, `${file}: </${tag}> 對不上 <${open && open.tag}>`);
            continue;
        }
        const attrs = {};
        for (const a of attrText.matchAll(/([\w:.-]+)\s*=\s*"([^"]*)"/g)) attrs[a[1]] = unescape(a[2]);
        const node = {tag, attrs, children: [], text: ''};
        stack[stack.length - 1].children.push(node);
        if (!selfClosing) stack.push(node);
    }
    assert.equal(stack.length, 1, `${file}: 有標籤沒有關閉`);
    assert.equal(rootNode.children.length, 1, `${file}: 最外層必須只有一個 <xml>`);
    assert.equal(rootNode.children[0].tag, 'xml', `${file}: 最外層必須是 <xml>`);
    return rootNode.children[0];
}

// ---------------------------------------------------------------------------
// 3. Check every name against the block specs, then hand the tree to the real translators.
// ---------------------------------------------------------------------------
const ALLOWED_CHILDREN = new Set(['field', 'value', 'statement', 'next', 'comment', 'mutation']);

function checkBlockNames(node, specs, file) {
    const type = node.attrs.type;
    assert.ok(type, `${file}: <${node.tag}> 少了 type`);
    const spec = specs[type] || CORE_BLOCKS[type];
    assert.ok(spec, `${file}: 不認得的積木「${type}」（已刪除的舊積木，或打錯字）`);
    for (const child of node.children) {
        assert.ok(ALLOWED_CHILDREN.has(child.tag), `${file}: ${type} 裡有非法的 <${child.tag}>`);
        const name = child.attrs.name;
        if (child.tag === 'field') {
            assert.ok(name in spec.fields, `${file}: ${type} 沒有欄位「${name}」`);
            const legal = spec.fields[name];
            if (legal) {
                assert.ok(legal.includes(child.text.trim()),
                    `${file}: ${type}.${name} = "${child.text.trim()}" 不在下拉選單 [${legal}] 裡`);
            }
        } else if (child.tag === 'value') {
            assert.ok(spec.valueInputs.has(name) || (spec.valueInputPattern && spec.valueInputPattern.test(name)),
                `${file}: ${type} 沒有數值插槽「${name}」`);
        } else if (child.tag === 'statement') {
            assert.ok(spec.statementInputs.has(name), `${file}: ${type} 沒有積木插槽「${name}」`);
        }
    }
    // Empty value inputs are a runtime error in the translators, so they're a bug in an example.
    // A present-but-empty <value> counts as empty — that is exactly what a deleted block leaves behind.
    for (const input of spec.valueInputs) {
        const slot = node.children.find(c => c.tag === 'value' && c.attrs.name === input);
        const filled = slot && slot.children.some(c => c.tag === 'block' || c.tag === 'shadow');
        assert.ok(filled, `${file}: ${type} 的數值插槽「${input}」是空的`);
    }
    for (const child of node.children) {
        for (const grand of child.children) {
            if (grand.tag === 'block' || grand.tag === 'shadow') checkBlockNames(grand, specs, file);
        }
    }
}

// XML node -> the small slice of the Blockly block API the translators actually use.
function fakeBlock(node, parent) {
    const firstBlock = (tag, name) => {
        const slot = node.children.find(c => c.tag === tag && (!name || c.attrs.name === name));
        const child = slot && slot.children.find(c => c.tag === 'block' || c.tag === 'shadow');
        return child || null;
    };
    const mutation = node.children.find(c => c.tag === 'mutation');
    const paramNames = mutation ? mutation.children.filter(c => c.tag === 'arg').map(c => c.attrs.name) : [];
    const self = {
        type: node.attrs.type,
        // The slice of Blockly's procedure/variable API the translators call.
        getProcedureCall: () => (mutation ? mutation.attrs.name : ''),
        getVars: () => paramNames,
        // Real Blockly's variable IDs are random and differ from the names, so the fake does the same.
        getVarModels: () => paramNames.map(n => ({getId: () => 'id:' + n, getName: () => n})),
        getField(name) {
            const f = node.children.find(c => c.tag === 'field' && c.attrs.name === name);
            return f ? {getText: () => f.text.trim()} : null;
        },
        getFieldValue(name) {
            const f = node.children.find(c => c.tag === 'field' && c.attrs.name === name);
            return f ? f.text.trim() : undefined;
        },
        getInputTargetBlock(name) {
            const child = firstBlock('value', name) || firstBlock('statement', name);
            return child ? fakeBlock(child, self) : null;
        },
        getNextBlock() {
            const child = firstBlock('next', null);
            return child ? fakeBlock(child, self) : null;
        },
        isEnabled: () => node.attrs.disabled !== 'true',
        getParent: () => parent || null
    };
    return self;
}

// Every block in the tree, like workspace.getAllBlocks() (collectFunctionDeclarations scans it).
function allFakeBlocks(nodes) {
    const out = [];
    const walk = n => {
        if (n.tag === 'block' || n.tag === 'shadow') out.push(fakeBlock(n, null));
        n.children.forEach(walk);
    };
    nodes.forEach(walk);
    return out;
}

// ---------------------------------------------------------------------------
// Run the real front-end code, then validate every example end to end.
// ---------------------------------------------------------------------------
const context = vm.createContext({console, TextEncoder, window: {addEventListener() {}}});
vm.runInContext(read('data/appIr.js') + '\n' + read('data/appJson.js') + '\n' + read('data/app.js'), context);
const specs = collectBlockSpecs();

// The manifest and the files must agree, or the drawer lists examples that 404.
const manifest = JSON.parse(read(`${EX_DIR}/index.json`));
assert.ok(Array.isArray(manifest.examples) && manifest.examples.length, 'index.json 沒有任何範例');
const xmlFiles = fs.readdirSync(path.join(root, EX_DIR)).filter(f => f.endsWith('.xml')).sort();
const ids = manifest.examples.map(e => e.id);
assert.deepEqual(ids.slice().sort().map(id => `${id}.xml`), xmlFiles, 'index.json 的 id 與 .xml 檔案對不起來');
assert.equal(new Set(ids).size, ids.length, 'index.json 有重複的 id');
for (const ex of manifest.examples) {
    // The id goes into a URL path in app.js, and the name/desc are the only guidance a
    // student gets before loading an example, so neither may be missing.
    assert.match(ex.id, /^[A-Za-z0-9_-]+$/, `範例 id「${ex.id}」只能用英數與 - _`);
    assert.ok(ex.name && ex.desc, `範例 ${ex.id} 少了 name 或 desc`);
    assert.ok(ex.desc.length <= 120, `範例 ${ex.id} 的 desc 太長（抽屜裡顯示不完）`);
}

// 69-71: run the generated program against a fake camera and record the wheels (forward = positive).
function checkFollowing(id, prog) {
    const none = {found:0, bearing10:0, distanceMm:-1, objFound:0, objX:-1, objY:-1, objW:-1, objH:-1};
    const procs = Object.fromEntries(prog.procedures.map(p => [p.name, p]));
    const start = () => {
        const b = {cam:{...none}, func:Array(8).fill(0), vars:{}, wheels:[0,0], log:[]};
        const num = e => typeof e === 'number' ? e : val(e);
        const val = e => {
            const bin = () => [num(e.left), num(e.right)];
            switch (e.command) {
                case 'math_number': return Number(e.number);
                case 'variable_get': return b.vars[e.variableName] ?? 0;
                case 'blockly_func_get': return b.func[e.idx];
                case 'math_constrain': return Math.min(Math.max(num(e.value), num(e.low)), num(e.high));
                case 'math_abs': return Math.abs(num(e.value));
                case 'amb82_vision':
                    assert.ok(e.field in none && (!e.field.startsWith('obj') || e.classId === 0), e.field);
                    return b.cam[e.field];
                case 'math_arithmetic': { const [l,r] = bin(); return {ADD:l+r, MINUS:l-r, MULTIPLY:l*r, DIVIDE:Math.trunc(l/r)}[e.operator]; }
                case 'logic_compare': { const [l,r] = bin(); return Number({EQ:l===r, LT:l<r, LTE:l<=r, GT:l>r, GTE:l>=r}[e.operator]); }
                case 'logic_operation': { const [l,r] = bin(); assert.equal(e.operator, 'AND'); return Number(l && r); }
                default: throw Error('unexpected value ' + JSON.stringify(e));
            }
        };
        const run = list => list.forEach(c => {
            switch (c.cmd || c.command) {
                case 'if': return run(val(c.condition) ? c.then : c.else);
                case 'variable_set': b.vars[c.variableName] = num(c.value); return;
                case 'blockly_func_set': b.func[c.idx] = num(c.value); return;
                case 'call': c.args.map(num).forEach((v,i) => { b.vars[procs[c.name].params[i]] = v; }); return run(procs[c.name].body);
                case 'pwm': assert.ok(c.motor === 3 || c.motor === 4); b.wheels[c.motor-3] = -Math.min(100, Math.max(-100, num(c.duty))) + 0; return;
                case 'stop': b.wheels = [0,0]; return;
                case 'delay': b.log.push([...b.wheels, num(c.ms)]); return;
                case 'amb82_set_mode': b.mode = c.mode; return;
                case 'blockly_func_declare': return;
                default: throw Error('unexpected step ' + JSON.stringify(c));
            }
        });
        run(prog.setup);
        // One loop round; returns [left, right, ms] for every wait.
        b.see = seen => { b.cam = {...none, ...seen}; b.log = []; run(prog.loop); return b.log; };
        return b;
    };
    const stopped = [[0,0,30]], wait = id.startsWith('70') ? 150 : 400;
    const left = ms => [[-100,100,ms],[0,0,wait]], right = ms => [[100,-100,ms],[0,0,wait]];
    const b = start();
    const person = (objX, objH = 60, objW = 20, objY = 50) => ({objFound:1, objX, objH, objW, objY});
    assert.equal(b.mode, id.startsWith('70') ? 'color' : 'objects');
    if (id.startsWith('69')) {
        assert.deepEqual(b.see({}), stopped, '69: 看不到人要停');
        assert.deepEqual(b.see(person(39)), left(40));
        assert.deepEqual(b.see(person(61)), right(40));
        assert.deepEqual(b.see(person(20)), left(90));
        assert.deepEqual(b.see(person(95)), right(100), '69: 一次最多轉 100 ms');
        for (const x of [40,50,60]) assert.deepEqual(b.see(person(x)), stopped);
        return;
    }
    if (id.startsWith('70')) {
        const tag = (distanceMm, bearing10 = 0) => ({found:1, distanceMm, bearing10});
        assert.deepEqual(b.see(tag(2000)), stopped, '70: 沒按跟隨不能動');
        b.func[2] = 1;
        assert.deepEqual(b.see(tag(601)), [[100,100,30]]);
        assert.deepEqual(b.see(tag(550)), [[100,100,30]], '70: 停車點之前不要抖動');
        assert.deepEqual(b.see(tag(500)), stopped);
        assert.deepEqual(b.see(tag(550)), stopped);
        assert.deepEqual(b.see(tag(900, -80)), [[87,100,30]]);
        assert.deepEqual(b.see(tag(900, 80)), [[100,87,30]]);
        assert.deepEqual(b.see(tag(900, 250)), right(100), '70: 偏太多先原地轉');
        assert.deepEqual(b.see(tag(300, -250)), left(100));
        assert.deepEqual(b.see({}), stopped, '70: 色標不見要停');
        b.func[2] = 0; assert.deepEqual(b.see(tag(2000)), stopped);
        return;
    }
    b.func[3] = 1;
    assert.deepEqual(b.see(person(50, 10)), stopped, '71: 沒標定不能動');
    const calibrate = seen => { b.func[2] = 1; const log = b.see(seen); b.func[2] = 0; return log; };
    assert.deepEqual(calibrate(person(50)), [[0,0,50]]);
    assert.equal(b.func[1], 60);
    assert.deepEqual(b.see(person(50, 60)), stopped);
    assert.deepEqual(b.see(person(50, 49)), stopped);
    assert.deepEqual(b.see(person(50, 47)), [[100,100,30]]);
    assert.deepEqual(b.see(person(50, 53)), [[100,100,30]]);
    assert.deepEqual(b.see(person(50, 54)), stopped);
    assert.deepEqual(b.see(person(50, 90)), stopped, '71: 太近只停，不後退');
    assert.deepEqual(b.see(person(35, 40)), [[85,100,30]]);
    assert.deepEqual(b.see(person(80, 40)), right(90));
    assert.deepEqual(b.see({}), stopped, '71: 看不到人要停');
    assert.deepEqual(b.see(person(50, 50)), stopped, '71: 重新看到人，不沿用之前的前進');
    // Head cut off by the top of the picture: compare the width instead.
    calibrate(person(50, 64, 34, 32));
    assert.equal(b.func[1], 34);
    assert.deepEqual(b.see(person(50, 62, 20, 31)), [[100,100,30]]);
    assert.deepEqual(b.see(person(50, 64, 33, 32)), stopped);
    // Older camera firmware sends no box size; calibrating without a person clears the target.
    calibrate(person(50, -1, -1)); assert.deepEqual(b.see(person(50, -1, -1)), stopped);
    calibrate({}); assert.deepEqual(b.see(person(50, 10)), stopped);
    calibrate(person(50)); b.func[3] = 0; assert.deepEqual(b.see(person(50, 10)), stopped);
}

assert.ok(manifest.series && typeof manifest.series === 'object', 'index.json 少了 series 對照表');

// Coverage: which block types does no example use?
// Enforced: every block type must be used by at least one example, or have an EXEMPT entry
// with a reason. A new block therefore needs a tools/examples_src/<id>.cjs example (or an EXEMPT line).
const REQUIRE_FULL_COVERAGE = true;
const EXEMPT = {
    // block type -> why it needs no example of its own
    // (arduino_setup / arduino_loop are in every example, so they never show up as uncovered.)
};
const usedTypes = new Set();

let totalBytes = 0;
for (const ex of manifest.examples) {
    const file = `${EX_DIR}/${ex.id}.xml`;
    const text = read(file);
    assert.ok(Object.prototype.hasOwnProperty.call(manifest.series, ex.series),
        `範例 ${ex.id} 的 series「${ex.series}」不在 index.json 的 series 對照表裡`);
    const foundTypes = [...new Set(text.match(/type="[^"]+"/g).map(s => s.slice(6, -1)))].sort();
    assert.deepEqual(ex.blocks, foundTypes, `範例 ${ex.id} 的 blocks 與 XML 實際用到的積木不一致`);
    foundTypes.forEach(t => usedTypes.add(t));
    totalBytes += Buffer.byteLength(text);
    // The requested six-output integration intentionally combines six lessons.
    const sixOutputs = ['49-i2c-six-outputs', '59-i2c-six-angles'].includes(ex.id);
    const following = ['70-amb82-follow-color', '71-amb82-follow-person'].includes(ex.id);
    const xmlLimit = sixOutputs || following ? 24576 : 8192;
    assert.ok(Buffer.byteLength(text) <= xmlLimit, `${file}: XML exceeds ${xmlLimit} bytes`);

    const xml = parseXml(text, file);
    const tops = xml.children.filter(c => c.tag === 'block');
    assert.ok(tops.length >= 1, `${file}: 沒有任何積木`);
    tops.forEach(t => checkBlockNames(t, specs, file));

    // Every type in the file must also have a translator, or running it throws at runtime.
    const types = new Set(text.match(/type="[^"]+"/g).map(s => s.slice(6, -1)));
    for (const type of types) {
        assert.doesNotThrow(() => context.getTranslator(type), `${file}: 「${type}」沒有翻譯器`);
    }

    // Finally: does it really become a valid PROG program?
    context.exampleTops = tops.map(n => fakeBlock(n, null));
    context.exampleAll = allFakeBlocks(tops);
    const prog = JSON.parse(JSON.stringify(vm.runInContext(`
        (function () {
            var chain = [];
            for (var i = 0; i < exampleTops.length; i++) for (var b = exampleTops[i]; b; b = b.getNextBlock()) chain.push(b);
            var ws = {getTopBlocks: () => chain, getAllBlocks: () => exampleAll};
            return buildProgJson(parseWorkspaceToIR(ws), ws);
        })()
    `, context)));
    if (ex.id === '64-blockly-directory') {
        assert.deepEqual(prog.functions.map(d=>[d.idx,d.id,d.role,d.name,d.unit,d.readable]), [
            [0,11,1,'目前顯示值',0,true],[1,21,2,'設定顯示值',0,false],[2,31,3,'顯示值已更新',6,true]
        ]);
        assert.ok(JSON.stringify(prog.loop).includes('"command":"blockly_emit_event","idx":2'));
    }
    if (ex.id === '67-amb82-color-gripper') {
        assert.deepEqual(prog.functions.map(f => [f.id, f.name, f.role, f.analog, f.readable]),
            ex.panel.map(p => [p.id, p.name, p.kind === 'lamp' ? 1 : 2, false, p.kind === 'lamp']));
        const [report, decision, pause] = prog.loop;
        assert.equal(report.idx, 0);
        assert.deepEqual(report.value, {command:'amb82_vision',field:'found'});
        assert.deepEqual(pause, {cmd:'delay',ms:50});
        assert.deepEqual(decision.then, [{cmd:'servo',ch:1,deg:100}]);
        assert.deepEqual(decision.else, [{cmd:'servo',ch:1,deg:90}]);
        function read(e, slots, fresh) {
            switch (e.command) {
                case 'blockly_func_get': return slots[e.idx];
                case 'math_number': return Number(e.number);
                case 'amb82_vision': assert.equal(e.field,'colorFresh'); return fresh;
                case 'logic_compare': assert.equal(e.operator,'EQ'); return read(e.left,slots,fresh) === read(e.right,slots,fresh);
                case 'logic_negate': return !read(e.content,slots,fresh);
                case 'logic_operation': {
                    const l=read(e.left,slots,fresh), r=read(e.right,slots,fresh);
                    assert.ok(['AND','OR'].includes(e.operator));
                    return e.operator==='AND' ? l && r : l || r;
                }
                default: throw Error('unexpected gripper condition '+e.command);
            }
        }
        for (const auto of [0,1]) for (const held of [0,1])
            for (const fresh of [0,1]) for (const seen of [0,1]) {
                const closes = read(decision.condition,[seen,held,auto],fresh);
                assert.equal(Boolean(closes), Boolean(auto ? fresh && seen : held));
            }
    }
    if (/^(69|70|71)-/.test(ex.id)) {
        assert.ok(Buffer.byteLength(JSON.stringify({json:prog, xml:text})) < 32768, `${file}: 存不進板子`);
        checkFollowing(ex.id, prog);
    }
    if (ex.id === '66-host-request-done') {
        assert.deepEqual(prog.functions.map(d=>[d.idx,d.id,d.role,d.name,d.analog,d.readable]), [
            [0,41,2,'夾取請求',false,false],[1,42,1,'夾取完成',false,true]
        ]);
        // Run the loop against a fake board: the host handshake must see done go 0 -> 1 -> 0.
        const board = {func:[0,0], limit:1, now:0, motor:null, vars:{}};
        const val = e => {
            switch (e.command) {
                case 'math_number': return Number(e.number);
                case 'blockly_func_get': return board.func[e.idx];
                case 'digitalRead': assert.equal(e.pin,'33'); return board.limit;
                case 'arduino_millis': return board.now;
                case 'variable_get': return board.vars[e.variableName] ?? 0;
                case 'math_arithmetic': assert.equal(e.operator,'MINUS'); return val(e.left) - val(e.right);
                case 'logic_compare': return {EQ:(a,b)=>a===b, GT:(a,b)=>a>b}[e.operator](val(e.left), val(e.right));
                default: throw Error('unexpected value '+e.command);
            }
        };
        const run = list => list.forEach(c => {
            if (c.command === 'if') return run(val(c.condition) ? c.then : c.else);
            if (c.command === 'blockly_func_set') return void (board.func[c.idx] = val(c.value));
            if (c.command === 'variable_set') return void (board.vars[c.variableName] = val(c.value));
            if (c.cmd === 'stop') return void (board.motor = 'stop');
            if (c.cmd === 'pwm') return void (board.motor = c.motor+':'+c.duty);
            if (c.cmd === 'delay') return;
            throw Error('unexpected step '+JSON.stringify(c));
        });
        const tick = (ms=20) => { board.now += ms; run(prog.loop); };
        board.func[1] = 1; tick();
        assert.deepEqual([board.func[1], board.motor], [0,'stop'], '66: no request clears done');
        board.func[0] = 1; tick();
        assert.deepEqual([board.func[1], board.motor], [0,'1:30'], '66: request closes the gripper');
        board.limit = 0; tick();
        assert.deepEqual([board.func[1], board.motor], [1,'stop'], '66: limit stops and reports done');
        board.limit = 1; tick();
        assert.deepEqual([board.func[1], board.motor], [1,'stop'], '66: done holds until the host withdraws');
        board.func[0] = 0; tick();
        assert.deepEqual([board.func[1], board.motor], [0,'stop'], '66: withdrawn request clears done');
        board.func[0] = 1; tick(); tick(3000);
        assert.deepEqual([board.func[1], board.motor], [0,'stop'], '66: local 3 s guard stops without done');
    }
    for (const servo of prog.setup.filter(c => c.cmd === 'servo')) {
        assert.equal(servo.deg, 90, `${file}: 舵機應從 90° 開始`);
    }
    if (/^(4[3-9])-i2c-/.test(ex.id)) {
        const combined = ex.id === '49-i2c-six-outputs';
        const count = combined ? 6 : 1;
        assert.deepEqual(prog.functions, Array.from({length:count}, (_,idx)=>({idx,analog:true,readable:true})));
        assert.deepEqual(prog.setup[0], {cmd:'stop'});
        const payload = JSON.stringify({program:prog, xml:text, autorun:false});
        assert.ok(Buffer.byteLength(payload) < 32768, `${file}: exceeds board save budget`);
        const first = Number(ex.id.slice(0,2));
        for (let i=0; i<count; ++i) {
            const motor = combined ? i < 4 : first <= 46;
            const port = combined ? (motor ? i+1 : i-3) : (motor ? first-42 : first-46);
            const cmd = prog.loop[i];
            if (motor) {
                assert.equal(cmd.command, 'if');
                assert.equal(cmd.then[0].cmd, 'pwm');
                assert.equal(cmd.else[0].cmd, 'pwm');
                assert.equal(cmd.then[0].motor, port);
                assert.equal(cmd.else[0].motor, port);
            } else {
                const seed = prog.setup.find(c => c.command === 'blockly_func_set' && Number(c.idx) === i);
                assert.equal(Number(seed?.value?.number ?? seed?.value), 90);
                assert.equal(cmd.cmd, 'servo');
                assert.equal(cmd.ch, port);
                assert.equal(cmd.deg.command, 'math_constrain');
            }
        }
        assert.equal(prog.loop.length, count + 1);
        assert.deepEqual(prog.loop[count], {cmd:'delay',ms:50});
    }
    assert.equal(prog.mode, 'PROG', `${file}: 不是 PROG 程式`);
    if (ex.id === '59-i2c-six-angles') {
        assert.ok(Buffer.byteLength(JSON.stringify({json:prog, xml:text})) < 32768);
        assert.deepEqual(prog.functions, Array.from({length:7}, (_,idx)=>({idx, analog:true, readable:true})));
        const gate = prog.loop[0];
        assert.equal(gate.condition.left.idx, 6);
        assert.equal(gate.condition.operator, 'EQ');
        assert.equal(Number(gate.condition.right.number), 5900);
        assert.equal(Number(prog.setup.find(c => c.command === 'blockly_func_set' && c.idx === 6).value.number), 0);
        for (const [i, motor] of [3, 4].entries()) {
            assert.ok(prog.setup.some(c => c.cmd === 'zero' && c.motor === motor));
            const [sample, change] = gate.then.slice(i * 2);
            assert.equal(sample.value.value.idx, motor - 1);
            assert.equal(Number(sample.value.low.number), -180);
            assert.equal(Number(sample.value.high.number), 180);
            assert.equal(change.condition.operator, 'NEQ');
            const [move, remember] = change.then;
            assert.equal(move.cmd, 'move_to');
            assert.equal(move.motor, motor);
            assert.equal(move.deg.left.variableName, sample.variableName);
            assert.equal(move.deg.right, 100); // protocol uses centidegrees
            assert.equal(remember.variableName, change.condition.right.variableName);
            assert.equal(remember.value.variableName, sample.variableName);
            const [stop, forget] = gate.else[i].then;
            assert.deepEqual(stop, {cmd:'stop', motor});
            assert.equal(forget.variableName, remember.variableName);
            assert.ok(Number(forget.value.number) > 180); // re-enable at the same angle
        }
    }
    assert.ok(Array.isArray(prog.setup) && Array.isArray(prog.loop), `${file}: 缺少 setup 或 loop`);
    if (ex.id === '65-ps4-stages') {
        assert.equal(prog.phaseKit,1);
        const phases=Object.fromEntries(prog.procedures.map(p=>[p.name,p.body]));
        assert.deepEqual(phases.__kit_match_manual[0].condition,{command:'ps4_button',key:7});
        assert.equal(phases.__kit_match_auto.length,1);
        continue;
    }
    if (ex.id === '50-two-board-match' || ex.id === '58-sumo-match') {
        assert.equal(prog.phaseKit, 1);
        assert.deepEqual(prog.setup, []);
        assert.deepEqual(prog.loop, []);
        const events = Object.fromEntries(prog.procedures.map(p => [p.name,p.body]));
        if (ex.id === '50-two-board-match') {
            assert.deepEqual(events.__kit_match_auto[0], {command:'match_drive',f:300,l:0,w:0});
        } else {
            const [cycle] = events.__kit_match_auto;
            assert.equal(cycle.command, 'while');
            assert.equal(cycle.mode, 'WHILE');
            assert.deepEqual(cycle.condition, {command:'logic_boolean',value:true});
            const [edge, pause] = cycle.do;
            assert.deepEqual(edge.condition.left, {command:'analogRead',pin:'32'});
            assert.equal(edge.condition.operator,'GT');
            assert.equal(Number(edge.condition.right.number),2000);
            const move = (f,w) => ({command:'match_drive',f,l:0,w});
            assert.deepEqual(edge.then, [move(0,0),move(-250,0),{cmd:'delay',ms:200},move(0,-250),{cmd:'delay',ms:180},move(0,0)]);
            const [sample,target] = edge.else;
            assert.deepEqual(sample.value,{command:'arduinoUltrasonic',trigPin:'2',echoPin:'33'});
            assert.equal(target.condition.operator,'AND');
            for (const [cond,op,n] of [[target.condition.left,'GT',0],[target.condition.right,'LTE',30]]) {
                assert.deepEqual(cond.left,{command:'variable_get',variableName:sample.variableName});
                assert.equal(cond.operator,op);
                assert.equal(Number(cond.right.number),n);
            }
            assert.deepEqual(target.then,[move(300,0)]);
            assert.deepEqual(target.else,[move(0,-220)]);
            assert.deepEqual(pause,{cmd:'delay',ms:30});
            const [,pin,claw] = events.__kit_match_manual;
            assert.deepEqual(pin,{command:'pinMode',pin:'15',mode:'INPUT_PULLUP'});
            assert.deepEqual(claw.condition.right.left,{command:'digitalRead',pin:'15'});
            assert.equal(claw.condition.right.operator,'NEQ');
            assert.equal(Number(claw.condition.right.right.number),0);
            assert.equal(claw.then[0].motor,1);
            assert.equal(Number(claw.then[0].duty.high.number),30);
            assert.deepEqual(events[claw.else[0].name],[{cmd:'stop',motor:1}]);
        }
        assert.equal(events.__kit_match_manual.some(c => c.command === 'if'), true);
        assert.deepEqual(prog.functions, [{idx:0,analog:true,readable:true}]);
        assert.ok(Buffer.byteLength(JSON.stringify({json:prog,xml:text})) < 32768);
        continue;
    }
    assert.ok(prog.loop.length || prog.setup.length, `${file}: setup 與 loop 都是空的`);
    // Examples must show both halves of the shape students will copy.
    assert.ok(text.includes('arduino_setup') && text.includes('arduino_loop'),
        `${file}: 範例要同時含 setup 與 loop 積木`);
    const commands = [...prog.setup, ...prog.loop];
    for (const c of commands) {
        assert.ok(c && (c.cmd || c.command), `${file}: 產出了沒有 cmd/command 的指令 ${JSON.stringify(c)}`);
    }
}
// 2027-01-01 re-evaluated: all of data/ is about 975 KiB in the 1700 KiB LittleFS partition,
// and the firmware writes nothing else there at run time.
assert.ok(totalBytes <= 224 * 1024, '範例總量超過 224 KiB，LittleFS 空間要重新評估');

// Known-good output for the examples shipped today; catches silent protocol drift
// (deg is fixed-point ×100, duty is signed ±100).
const EXPECTED = {
    '01-motor-pwm': prog => {
        assert.deepEqual(prog.setup, [{cmd: 'stop'}]);   // MOTOR=0 (全部) 不帶 motor 欄位
        assert.deepEqual(prog.loop, [
            {cmd: 'pwm', motor: 1, duty: 50}, {cmd: 'delay', ms: 1000},
            {cmd: 'stop', motor: 1}, {cmd: 'delay', ms: 1000}
        ]);
    },
    '02-servo-angle': prog => {
        assert.deepEqual(prog.setup, [{cmd: 'servo', ch: 1, deg: 90}]);
        assert.deepEqual(prog.loop[0], {cmd: 'servo', ch: 1, deg: 90});
        assert.deepEqual(prog.loop[2], {cmd: 'servo', ch: 1, deg: 0});
    },
    '24-procedure': prog => {
        assert.deepEqual(prog.loop[0], {command: 'call', name: '抖一下', args: []});
        assert.equal(prog.procedures.length, 1);
        assert.equal(prog.procedures[0].name, '抖一下');
    },
    '26-run-once': prog => {
        assert.deepEqual(prog.setup[1], {command: 'variable_set', variableName: 'done',
            value: {command: 'logic_boolean', value: false}});
        assert.equal(prog.loop[0].condition.command, 'logic_negate');
    },
    '41-i2c-param-in': prog => {
        assert.deepEqual(prog.functions, [{idx: 0, analog: true, readable: false}]);
        const seed = prog.setup.find(c => c.command === 'blockly_func_set' && Number(c.idx) === 0);
        assert.equal(Number(seed?.value?.number ?? seed?.value), 90);
        assert.equal(prog.loop[0].cmd, 'servo');
        assert.equal(prog.loop[0].deg.command, 'math_constrain');
    },
    '42-i2c-report': prog => {
        assert.deepEqual(prog.functions, [{idx: 0, analog: true, readable: true}]);
        assert.equal(prog.loop[0].command, 'blockly_func_set');
    },
    // Parameter keys must equal the names the body's variable_get blocks use, or every parameter reads 0.
    '53-car-time-param': prog => {
        assert.deepEqual(prog.procedures[0].params, ['毫秒']);
        assert.deepEqual(prog.procedures[0].body[2], {cmd: 'delay', ms: {command: 'variable_get', variableName: '毫秒'}});
    },
    // A signed duty from a variable keeps its sign (FORWARD passes it through unchanged).
    '54-car-drive-lr': prog => {
        assert.deepEqual(prog.procedures[0].params, ['左輪', '右輪']);
        assert.deepEqual(prog.procedures[0].body[1], {cmd: 'pwm', motor: 2, duty: {command: 'variable_get', variableName: '右輪'}});
        assert.equal(prog.setup[7].args[1].number, '-50');
    },
    '57-sumo-car': prog => {
        const [edge] = prog.loop;
        assert.deepEqual(prog.setup, [{cmd:'stop'}]);
        assert.equal(edge.condition.operator, 'GT');
        assert.deepEqual(edge.condition.left, {command:'analogRead',pin:'32'});
        assert.equal(Number(edge.condition.right.number), 2000);
        const motors = (l,r) => [{cmd:'pwm',motor:1,duty:l},{cmd:'pwm',motor:2,duty:r}];
        assert.deepEqual(edge.then, [{cmd:'stop'},...motors(-25,-25),{cmd:'delay',ms:200},
            ...motors(25,-25),{cmd:'delay',ms:180},{cmd:'stop'}]);
        const [distance, target] = edge.else;
        assert.deepEqual(distance.value, {command:'arduinoUltrasonic',trigPin:'2',echoPin:'33'});
        assert.equal(target.condition.operator, 'AND');
        for (const [condition,op,bound] of [[target.condition.left,'GT',0],[target.condition.right,'LTE',30]]) {
            assert.equal(condition.operator,op);
            assert.deepEqual(condition.left,{command:'variable_get',variableName:distance.variableName});
            assert.equal(Number(condition.right.number),bound);
        }
        assert.deepEqual(target.then,motors(30,30));
        assert.deepEqual(target.else,motors(22,-22));
    },
    '11-ultrasonic-stop': prog => {
        assert.equal(prog.loop[1].command, 'if');
        assert.deepEqual(prog.loop[1].then, [{cmd: 'stop', motor: 1}]);
        assert.deepEqual(prog.loop[1].else, [{cmd: 'pwm', motor: 1, duty: 40}]);
    }
};
for (const ex of manifest.examples) {
    const check = EXPECTED[ex.id];
    if (!check) continue;
    const xml = parseXml(read(`${EX_DIR}/${ex.id}.xml`), ex.id);
    const expectTops = xml.children.filter(c => c.tag === 'block');
    context.exampleTops = expectTops.map(n => fakeBlock(n, null));
    context.exampleAll = allFakeBlocks(expectTops);
    check(JSON.parse(JSON.stringify(vm.runInContext(`
        (function () {
            var chain = [];
            for (var i = 0; i < exampleTops.length; i++) for (var b = exampleTops[i]; b; b = b.getNextBlock()) chain.push(b);
            var ws = {getTopBlocks: () => chain, getAllBlocks: () => exampleAll};
            return buildProgJson(parseWorkspaceToIR(ws), ws);
        })()
    `, context))));
}

// A typo'd element id would make the examples panel silently show nothing, so check the wiring too.
const page = read('data/blockly.html');
const app = read('data/app.js');
assert.match(page, /id="exampleList"/, 'blockly.html 少了 #exampleList');
assert.match(app, /getElementById\('exampleList'\)/, 'app.js 沒有接上 #exampleList');
assert.match(page, /id="examplesBtn"/, 'blockly.html 的頂列少了 📚 範例按鈕');
assert.match(page, /id="examplesSheet"/, 'blockly.html 少了範例面板');
assert.match(app, /\$\('examplesBtn'\)/, 'app.js 沒有接上頂列的範例按鈕');
assert.match(page, /appBlock\.js\?v=([\w-]+)"/, 'blockly.html 的 script 少了 ?v= 版本字串');

const allTypes = [...Object.keys(specs), ...Object.keys(CORE_BLOCKS)];
const uncovered = allTypes.filter(t => !usedTypes.has(t) && !(t in EXEMPT));
if (uncovered.length) {
    console.warn(`WARNING: ${uncovered.length}/${allTypes.length} 種積木沒有任何範例用到:`);
    console.warn('  ' + uncovered.join(', '));
    assert.ok(!REQUIRE_FULL_COVERAGE, '積木涵蓋率未達 100%（REQUIRE_FULL_COVERAGE）');
}

console.log(`examples ok: ${manifest.examples.length} 支，共 ${(totalBytes / 1024).toFixed(1)} KB`);
