const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const test = require('node:test');
const vm = require('node:vm');

const source = fs.readFileSync(path.join(__dirname, '../www/max80.js'), 'utf8');

function load(handler, status = false) {
    const context = vm.createContext({
	ArrayBuffer, Uint8Array, Uint32Array, DataView, TextEncoder,
	document: {
	    addEventListener() {},
	    createElement() {
		return { sheet: { rules: [], deleteRule() {}, insertRule() {} } };
	    },
	    head: { append() {} },
	    documentElement: { lang: 'en' }
	},
	HTMLElement: class {},
	HTMLInputElement: class {},
	customElements: { define() {} },
	fetch(url, options) {
	    if (url == '/sys/lang')
		return new Promise(() => {});
	    return handler(url, options);
	}
    });
    vm.runInContext(source + '\nglobalThis.api = { rpc, RpcOpcode };', context);
    if (status) {
	const html = fs.readFileSync(path.join(__dirname, '../www/status.html'), 'utf8');
	const form = html.match(/<form\b[^>]*id="abcctl"[^>]*>[\s\S]*?<\/form>/)[0];
	const submit = form.match(/onsubmit="([^"]+)"/)[1];
	assert.match(form, /<output\b/);
	vm.runInContext(fs.readFileSync(path.join(__dirname, '../www/status.js'), 'utf8'),
			context);
	context.api.submit = vm.runInContext('(function(event) {' + submit + '})',
					    context);
    }
    return context.api;
}

function reply({ status = 0, detail = 0, result = [0, 0, 0, 0],
		 data = new Uint8Array(0) } = {}) {
    const buffer = new ArrayBuffer(36 + data.length);
    const view = new DataView(buffer);
    view.setUint32(0, 0xfedcba98, true);
    view.setUint32(4, status, true);
    view.setUint32(8, detail, true);
    view.setUint32(12, data.length, true);
    result.forEach((word, i) => view.setUint32(16 + 4*i, word, true));
    view.setUint32(32, 0x87654321, true);
    new Uint8Array(buffer, 36).set(data);
    return { ok: true, arrayBuffer: async () => buffer };
}

test('RPC encodes the wire header and a UTF-8 path', async () => {
    const { rpc, RpcOpcode } = load((url, options) => {
	assert.equal(url, '/sys/rpc');
	assert.equal(options.method, 'POST');
	assert.equal(options.mode, 'same-origin');
	assert.equal(options.credentials, 'same-origin');
	assert.equal(options.redirect, 'error');
	assert.equal(options.cache, 'no-store');
	assert.equal(options.headers['Content-Type'], 'application/octet-stream');
	const view = new DataView(options.body.buffer);
	assert.equal(view.getUint32(0, true), 0);
	assert.equal(view.getUint32(4, true), 1);
	assert.equal(view.getUint32(12, true), 0);
	assert.equal(view.getUint32(16, true), 0x80000001);
	assert.equal(view.getUint32(20, true), 0xffffffff);
	assert.equal(view.getUint32(24, true), 0);
	assert.equal(view.getUint32(28, true), 0);
	assert.equal(view.getUint32(32, true), 0);
	const expected = new TextEncoder().encode('caf\u00e9.bin\0');
	assert.equal(view.getUint32(8, true), expected.length);
	assert.deepEqual(options.body.subarray(36), expected);
	return reply({ result: [0xffffffff, 2, 3, 4] });
    });
    const response = await rpc(RpcOpcode.OPEN, {
	args: new Uint32Array([0x80000001, 0xffffffff]), data: 'caf\u00e9.bin'
    });
    assert.equal(response.session, 0xfedcba98);
    assert.equal(response.sequence, 0x87654321);
    assert.deepEqual(Array.from(response.result), [0xffffffff, 2, 3, 4]);
    assert.equal(response.length, 0);
    assert.equal(response.data.length, 0);
});

test('RPC respects view boundaries and full-size binary transfers', async () => {
    const bytes = Uint8Array.from({ length: 16386 }, (_, i) => i);
    const expected = bytes.subarray(1, 16385);
    const { rpc } = load((url, options) => {
	assert.deepEqual(options.body.subarray(36), expected);
	return reply({ data: expected });
    });
    for (const data of [
	new DataView(bytes.buffer, 1, 16384),
	expected,
	expected.slice().buffer
    ]) {
	const response = await rpc(3, { args: [7, 0, 0, 16384], data,
				       maxOutput: 16384 });
	assert.equal(response.length, 16384);
	assert.deepEqual(response.data, expected);
    }
});

test('RPC returns protocol errors and partial data without retrying', async () => {
    let calls = 0;
    const { rpc } = load(() => {
	calls++;
	return reply({ status: 7, detail: 1, result: [2, 0, 0, 0],
		       data: new Uint8Array([0x41, 0x42]) });
    });
    const response = await rpc(2, { args: [16, 0, 0, 8], maxOutput: 8 });
    assert.equal(response.status, 7);
    assert.equal(response.detail, 1);
    assert.deepEqual(response.data, new Uint8Array([0x41, 0x42]));
    assert.equal(calls, 1);
});

test('RPC rejects invalid requests before sending them', async () => {
    const { rpc } = load(() => assert.fail('Unexpected fetch'));
    for (const [opcode, options] of [
	[-1], [1.5], [NaN], [0x100000000], ['1'],
	[1, { args: [1, 2, 3, 4, 5] }], [1, { args: [-1] }],
	[1, { args: [1.5] }], [1, { args: [undefined] }],
	[1, { args: [0x100000000] }], [1, { args: '1' }],
	[1, { maxOutput: -1 }], [1, { maxOutput: 16385 }],
	[1, { maxOutput: 1.5 }], [1, { data: {} }],
	[1, { data: new Uint8Array(16385) }],
	[1, { data: 'x'.repeat(16384) }]
    ])
	await assert.rejects(rpc(opcode, options), /RPC/);
});

test('RPC propagates HTTP and network failures without retrying', async () => {
    for (const status of [400, 503, 504]) {
	let calls = 0;
	const { rpc } = load(() => {
	    calls++;
	    return { ok: false, status,
		     arrayBuffer: () => assert.fail('Unexpected body read') };
	});
	await assert.rejects(rpc(10), error => error.httpStatus == status);
	assert.equal(calls, 1);
    }
    const failure = new Error('Connection lost');
    let calls = 0;
    const { rpc } = load(() => {
	calls++;
	throw failure;
    });
    await assert.rejects(rpc(10), error => error === failure);
    assert.equal(calls, 1);
});

test('RPC rejects truncated, oversized and inconsistent responses', async () => {
    const cases = [
	new ArrayBuffer(35),
	new ArrayBuffer(37),
	await reply().arrayBuffer(),
	await reply().arrayBuffer(),
	await reply().arrayBuffer()
    ];
    new DataView(cases[2]).setUint32(0, 0, true);
    new DataView(cases[3]).setUint32(32, 0, true);
    new DataView(cases[4]).setUint32(12, 1, true);
    for (const buffer of cases) {
	const { rpc } = load(() => ({ ok: true, arrayBuffer: async () => buffer }));
	await assert.rejects(rpc(10), /Invalid RPC response/);
    }
});

function reset_form() {
    const button = { disabled: false };
    const output = { textContent: 'Previous error' };
    const classes = new Set(['err', 'done']);
    const form = {
	elements: { reset: button },
	getElementsByTagName(tag) {
	    assert.equal(tag, 'output');
	    return [output];
	},
	classList: {
	    toggle(name, value) {
		if (value)
		    classes.add(name);
		else
		    classes.delete(name);
		return !!value;
	    }
	}
    };
    const event = {
	currentTarget: form, defaultPrevented: false,
	preventDefault() { this.defaultPrevented = true; }
    };
    return { event, button, output, classes };
}

test('Reset button sends one ABC reset and shows completion without submitting',
     async () => {
    let resolve, calls = 0;
    const api = load((url, options) => {
	calls++;
	assert.equal(url, '/sys/rpc');
	assert.equal(options.body.length, 36);
	const view = new DataView(options.body.buffer);
	assert.equal(view.getUint32(4, true), 10);
	assert.equal(view.getUint32(8, true), 0);
	assert.equal(view.getUint32(12, true), 0);
	return new Promise(done => { resolve = done; });
    }, true);
    const { event, button, output, classes } = reset_form();
    const pending = api.submit(event);
    assert.equal(event.defaultPrevented, true);
    assert.equal(button.disabled, true);
    assert.equal(output.textContent, '');
    assert.equal(classes.has('running'), true);
    assert.equal(classes.has('err'), false);
    await api.submit(event);
    assert.equal(calls, 1);
    resolve(reply());
    await pending;
    assert.equal(button.disabled, false);
    assert.equal(classes.has('running'), false);
    assert.equal(classes.has('done'), true);
    assert.equal(classes.has('ok'), true);
    assert.equal(classes.has('err'), false);
    assert.equal(output.textContent, 'OK');
});

test('Reset button displays RPC and transport failures and permits another attempt',
     async () => {
    for (const [handler, message] of [
	[() => reply({ status: 12, detail: 8 }), /12.*8/],
	[() => ({ ok: false, status: 503 }), /503/],
	[() => { throw new Error('Connection lost'); }, /Connection lost/]
    ]) {
	let calls = 0;
	const api = load((url, options) => {
	    calls++;
	    return calls == 1 ? handler(url, options) : reply();
	}, true);
	const { event, button, output, classes } = reset_form();
	await api.submit(event);
	assert.equal(event.defaultPrevented, true);
	assert.equal(button.disabled, false);
	assert.equal(classes.has('running'), false);
	assert.equal(classes.has('done'), true);
	assert.equal(classes.has('ok'), false);
	assert.equal(classes.has('err'), true);
	assert.match(output.textContent, message);
	await api.submit(event);
	assert.equal(calls, 2);
	assert.equal(button.disabled, false);
	assert.equal(classes.has('ok'), true);
	assert.equal(classes.has('err'), false);
	assert.equal(output.textContent, 'OK');
    }
});
