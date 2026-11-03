// Run with Node.js: node tests/adapter_transport_test.cjs
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const {TextEncoder, TextDecoder} = require('node:util');

const html = fs.readFileSync(path.join(__dirname, '../interface/index.html'), 'utf8');
const scripts = [...html.matchAll(/<script\b[^>]*>([\s\S]*?)<\/script>/g)].map(m => m[1]);
assert.equal(scripts.length, 2);
const encoder = new TextEncoder();
const decoder = new TextDecoder();
const bytes = s => encoder.encode(s);
const plain = o => JSON.parse(JSON.stringify(o));
const deferred = () => {
  let resolve, reject;
  const promise = new Promise((a, b) => { resolve = a; reject = b; });
  return {promise, resolve, reject};
};
const result = data => ({status: 'ok', data: new DataView(data.buffer, data.byteOffset, data.byteLength)});
const settle = async () => { for (let i = 0; i < 32; ++i) await Promise.resolve(); };

function iface(number, cls, subclass = 0, endpoints = []) {
  const alt = {alternateSetting: 0, interfaceClass: cls, interfaceSubclass: subclass, endpoints};
  return {interfaceNumber: number, alternates: [alt], alternate: alt};
}
function config({mouse = false, control = mouse ? 2 : 1, input = 3, output = 3} = {}) {
  const interfaces = [iface(0, 3)];
  if (mouse) interfaces.push(iface(1, 3));
  interfaces.push(iface(control, 2, 2, [{type: 'interrupt', direction: 'in', endpointNumber: 2, packetSize: 8}]));
  interfaces.push(iface(control + 1, 10, 0, [
    {type: 'bulk', direction: 'in', endpointNumber: input, packetSize: 64},
    {type: 'bulk', direction: 'out', endpointNumber: output, packetSize: 64},
  ]));
  return {configurationValue: 1, interfaces};
}

class UsbDevice {
  constructor(options = {}) {
    this.configurations = [config(options)];
    this.configuration = options.unconfigured ? null : this.configurations[0];
    this.opened = false;
    this.claimed = []; this.controls = []; this.reads = []; this.incoming = [];
    this.output = []; this.readCalls = []; this.altCalls = []; this.closeCount = 0;
  }
  async open() { this.opened = true; }
  async selectConfiguration(value) {
    assert.equal(this.configuration, null, 'must not reconfigure a working keyboard');
    this.configuration = this.configurations.find(c => c.configurationValue === value);
  }
  async claimInterface(number) {
    const selected = this.configuration.interfaces.find(i => i.interfaceNumber === number);
    assert(!selected.alternates.some(a => a.interfaceClass === 3), 'must never claim HID');
    if (number === this.failClaim) throw new Error('Interface in use');
    this.claimed.push(number);
  }
  async selectAlternateInterface(number, alternate) { this.altCalls.push([number, alternate]); }
  async controlTransferOut(setup, data) {
    this.controls.push({setup: plain(setup), data: data ? [...data] : []});
    return {status: setup.request === this.failControl ? 'stall' : 'ok'};
  }
  transferIn(endpoint, length) {
    this.readCalls.push([endpoint, length]);
    const pending = deferred(); this.reads.push(pending);
    if (this.incoming.length) this.deliver(this.incoming.shift());
    return pending.promise;
  }
  deliver(item) {
    if (!this.reads.length) { this.incoming.push(item); return; }
    const pending = this.reads.shift();
    if (item instanceof Error) pending.reject(item);
    else pending.resolve(item);
  }
  async transferOut(endpoint, data) {
    if (this.writeGate) { const gate = this.writeGate; this.writeGate = null; await gate.promise; }
    if (this.failOut) return {status: this.failOut, bytesWritten: 0};
    const n = Math.min(this.maxWritten ?? data.byteLength, data.byteLength);
    this.output.push({endpoint, data: [...data.subarray(0, n)]});
    return {status: 'ok', bytesWritten: n};
  }
  reset() { assert.fail('must not reset the keyboard to configure it'); }
  async close() {
    ++this.closeCount; this.opened = false;
    for (const pending of this.reads.splice(0)) pending.reject(new Error('USB connection closed'));
  }
  written() { return decoder.decode(Uint8Array.from(this.output.flatMap(o => o.data))); }
}

function transport() {
  const context = vm.createContext({});
  vm.runInContext(scripts[0], context);
  return context.AdapterTransport;
}
function nativePort() {
  const raw = {reads: [], writes: [], closed: 0, released: 0};
  raw.open = async options => { raw.options = options; };
  raw.reader = {
    read() { const p = deferred(); raw.reads.push(p); return p.promise; },
    async cancel() { for (const p of raw.reads.splice(0)) p.resolve({done: true}); },
    releaseLock() { assert.equal(raw.reads.length, 0); ++raw.released; },
  };
  raw.writer = {async write(data) { raw.writes.push([...data]); }, releaseLock() { ++raw.released; }};
  raw.readable = {getReader: () => raw.reader};
  raw.writable = {getWriter: () => raw.writer};
  raw.close = async () => { ++raw.closed; };
  return raw;
}
function ui(device, navigatorOverrides = {}, secure = true) {
  const nodes = new Map();
  const node = () => ({textContent: '', disabled: false, hidden: true, scrollTop: 0, scrollHeight: 0,
    children: [], append(...items) { this.children.push(...items); }, replaceChildren() { this.children = []; }});
  const document = {getElementById(id) {
    if (!nodes.has(id)) nodes.set(id, node());
    return nodes.get(id);
  }, createElement: node};
  document.getElementById('transport').value = 'auto';
  const nav = {userAgent: 'Chrome Android',
    usb: {requestDevice: async () => device}, ...navigatorOverrides};
  const context = vm.createContext({document, navigator: nav, window: {isSecureContext: secure}, TextEncoder, TextDecoder});
  for (const source of scripts) vm.runInContext(source, context);
  return {get: id => document.getElementById(id), context};
}

async function run() {
  const tests = [];
  const test = (name, fn) => tests.push({name, fn});
  test('Android chooses USB even when native serial exists', () => {
    const api = transport();
    assert.equal(api.choose({userAgent: 'Android', usb: {requestDevice() {}}, serial: {requestPort() {}}}), 'usb');
    assert.equal(api.choose({userAgentData: {platform: 'Android'}, usb: {requestDevice() {}}, serial: {requestPort() {}}}), 'usb');
  });
  test('desktop prefers native serial; explicit USB overrides it', () => {
    const nav = {usb: {requestDevice() {}}, serial: {requestPort() {}}};
    assert.equal(transport().choose(nav), 'serial');
    assert.equal(transport().choose(nav, 'usb'), 'usb');
    assert.equal(transport().choose({usb: nav.usb}), 'usb');
    assert.throws(() => transport().choose({}), /browser/);
  });
  test('CDC-only chooser runs in the initiating click', async () => {
    const device = new UsbDevice(); let called = false;
    const pending = transport().open({userAgent: 'Android', usb: {requestDevice(options) {
      called = true; assert.deepEqual(plain(options), {filters: [{classCode: 2, subclassCode: 2}]});
      return Promise.resolve(device);
    }}});
    assert(called); const port = await pending; await port.close();
  });
  for (const mouse of [false, true]) test(`discovers CDC with mouse=${mouse}, preserves HID`, async () => {
    const d = new UsbDevice({mouse}); const p = await transport().openUsb(d);
    assert.deepEqual(d.claimed, mouse ? [2, 3] : [1, 2]);
    assert.deepEqual(d.controls[0], {setup: {requestType: 'class', recipient: 'interface', request: 0x20,
      value: 0, index: mouse ? 2 : 1}, data: [0, 194, 1, 0, 0, 0, 8]});
    assert.equal(d.controls[1].setup.request, 0x22); assert.equal(d.controls[1].setup.value, 1);
    await p.close(); assert.equal(d.controls[2].setup.value, 0); assert.equal(d.closeCount, 1);
  });
  test('discovers different endpoints and selects an initial configuration', async () => {
    const d = new UsbDevice({control: 5, input: 7, output: 4, unconfigured: true});
    const p = await transport().openUsb(d); d.deliver(result(bytes('STATUS\n')));
    assert.equal(decoder.decode((await p.read()).value), 'STATUS\n');
    await p.write(bytes('SCAN\n'));
    assert.deepEqual(d.readCalls, [[7, 64]]); assert.equal(d.output[0].endpoint, 4);
    await p.close();
  });
  test('claims CDC before selecting its alternate setting', async () => {
    const d = new UsbDevice(); const c = d.configuration.interfaces[1];
    c.alternates[0].alternateSetting = 1; c.alternate = {alternateSetting: 0};
    const p = await transport().openUsb(d); assert.deepEqual(d.altCalls, [[1, 1]]); await p.close();
  });
  test('keyboard-only firmware gives a useful error and releases its handle', async () => {
    const d = new UsbDevice(); d.configuration.interfaces = [iface(0, 3)];
    await assert.rejects(transport().openUsb(d), /configuration.*UF2|configuration.*uf2/);
    assert.deepEqual(d.claimed, []); assert.equal(d.closeCount, 1);
  });
  test('setup and partial claim failures release the device', async () => {
    for (const option of ['failControl', 'failClaim']) {
      const d = new UsbDevice(); d[option] = option === 'failControl' ? 0x22 : 2;
      await assert.rejects(transport().openUsb(d)); assert.equal(d.opened, false); assert.equal(d.closeCount, 1);
    }
  });
  test('reads honor DataView offsets', async () => {
    const d = new UsbDevice(); const p = await transport().openUsb(d);
    const data = bytes('ignoreSTATUS\ntrailer'); d.deliver(result(data.subarray(6, 13)));
    assert.equal(decoder.decode((await p.read()).value), 'STATUS\n'); await p.close();
  });
  test('chunks long commands and retries partial writes without interleaving', async () => {
    const d = new UsbDevice(); d.maxWritten = 7; const p = await transport().openUsb(d);
    const first = 'X'.repeat(130) + '\n';
    await Promise.all([p.write(bytes(first)), p.write(bytes('STATUS\n'))]);
    assert.equal(d.written(), first + 'STATUS\n'); assert(d.output.every(o => o.data.length <= 64)); await p.close();
  });
  test('transfer stalls and zero-length writes are errors', async () => {
    for (const fail of ['stall', 'zero']) {
      const d = new UsbDevice(); const p = await transport().openUsb(d);
      if (fail === 'stall') d.failOut = 'stall'; else d.maxWritten = 0;
      await assert.rejects(p.write(bytes('SCAN\n')), /USB write failed/); await p.close();
    }
    const d = new UsbDevice(); const p = await transport().openUsb(d);
    d.deliver({status: 'stall'}); await assert.rejects(p.read(), /USB read failed/); await p.close();
  });
  test('closing aborts an idle read, is idempotent, and prevents more writes', async () => {
    const d = new UsbDevice(); const p = await transport().openUsb(d); const read = p.read();
    await Promise.all([p.close(), p.close()]); assert.equal((await read).done, true);
    assert.equal(d.closeCount, 1); await assert.rejects(p.write(bytes('STATUS\n')), /closed/);
  });
  test('native desktop connection retains serial settings and cancels reads on close', async () => {
    const raw = nativePort(); const p = await transport().openSerial(raw); const read = p.read();
    assert.deepEqual(plain(raw.options), {baudRate: 115200}); await p.write(bytes('SCAN\n'));
    assert.equal(decoder.decode(Uint8Array.from(raw.writes[0])), 'SCAN\n');
    await Promise.all([p.close(), p.close()]); assert.equal((await read).done, true);
    assert.equal(raw.closed, 1); assert.equal(raw.released, 2);
  });
  test('native open failures release acquired locks and close the port', async () => {
    const raw = nativePort(); raw.writable.getWriter = () => { throw new Error('Writer failed'); };
    await assert.rejects(transport().openSerial(raw), /Writer failed/);
    assert.equal(raw.closed, 1); assert.equal(raw.released, 1);
  });
  test('page connects Android through USB and parses split UTF-8 responses', async () => {
    const d = new UsbDevice(); let nativeCalls = 0;
    const page = ui(d, {serial: {requestPort() { ++nativeCalls; throw new Error('wrong chooser'); }}});
    await page.get('open').onclick(); assert.equal(nativeCalls, 0); assert.equal(d.written(), 'STATUS\n');
    const text = bytes('DEVICE\t0\tAA:BB\t-20\tClavier é\tBLE\r\nSTATUS\tKeyboard ready\r\n');
    const split = text.indexOf(195) + 1;
    d.deliver(result(text.subarray(0, split))); await settle(); d.deliver(result(text.subarray(split))); await settle();
    assert.equal(page.get('status').textContent, 'Keyboard ready');
    assert.equal(page.get('devices').children[0].children[0].textContent, 'Clavier é');
    await page.get('close').onclick(); await settle(); assert.equal(page.get('open').disabled, false);
    assert.equal(page.get('status').textContent, 'Adapter port closed');
  });
  test('page distinguishes chooser cancellation from a connected port', async () => {
    const error = new Error('No device selected'); error.name = 'NotFoundError';
    const page = ui(null, {usb: {requestDevice: async () => { throw error; }}});
    await page.get('open').onclick(); assert.match(page.get('status').textContent, /configuration firmware/);
    assert.equal(page.get('open').disabled, false); assert.equal(page.get('scan').disabled, true);
  });
  test('plain HTTP is rejected before requesting USB permission', async () => {
    let requests = 0;
    const page = ui(null, {usb: {requestDevice() { ++requests; }}}, false);
    await page.get('open').onclick(); assert.equal(requests, 0); assert.match(page.get('status').textContent, /HTTPS/);
  });
  test('unplugging cleans up the page and permits a fresh connection', async () => {
    const d = new UsbDevice(); const page = ui(d); await page.get('open').onclick();
    d.deliver(new Error('Device disconnected')); await settle();
    assert.equal(page.get('open').disabled, false); assert.equal(page.get('scan').disabled, true);
    assert.match(page.get('status').textContent, /Device disconnected/);
    await page.get('open').onclick(); assert.equal(page.get('scan').disabled, false);
    await page.get('close').onclick();
  });
  for (const {name, fn} of tests) {
    try { await fn(); } catch (error) { error.message = `${name}: ${error.message}`; throw error; }
  }
  return {passed: tests.length};
}

module.exports = {run};
if (require.main === module) run().then(result => console.log(`${result.passed} adapter transport tests passed`));
