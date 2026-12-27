const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const src = fs.readFileSync(__dirname + '/../Resources/webui/riffhouse.js','utf8');
const elements = {};
for (const [, id] of src.matchAll(/id="(rh\w+)"/g))
  elements[id] = {addEventListener(type, fn) { this[type] = fn; }};
const calls = [];
const sandbox = {
  document: {getElementById: id => elements[id]},
  callNative: async (name, value) => {
    calls.push([name, value]);
    if (name === 'rhRigInfo') return {rate:48000,frames:64,external:true};
    return 'Requested';
  }
};
vm.runInNewContext(src.slice(src.indexOf('  function rigLevel'),src.indexOf('  function renderTuner')), sandbox);
(async () => {
  assert.match(sandbox.rigLevel({rms:0}), /silent/);
  assert.match(sandbox.rigLevel({rms:0.1,hz:110,clarity:.93}), /-20 dBFS RMS · pitch detected/);
  assert.match(sandbox.rigLevel({rms:0.1,hz:110,clarity:.1}), /clear note/);
  sandbox.initRocksmith();
  await new Promise(setImmediate);
  assert.match(elements.rhRigFormat.textContent, /1.33 ms per block/);
  assert.equal(elements.rhMonitorExt.checked,true);
  assert.equal(calls.length,1);
  const pending = elements.rhCheckRig.onclick();
  elements.rhMonitorExt.checked=false;
  elements.rhMonitorExt.change();
  await pending;
  assert.equal(elements.rhMonitorExt.checked,false);
  for (const key of ['steam','mac','learn']) {
    elements.rhEdition.value=key;
    await elements.rhLaunchRS.onclick();
    assert.deepEqual(calls.at(-1),['rhLaunchRocksmith',key]);
    assert.equal(elements.rhRigResult.textContent,'Requested');
  }
  console.log('Rocksmith UI checks passed (mock JUCE bridge)');
})().catch(e=>{console.error(e);process.exitCode=1;});
