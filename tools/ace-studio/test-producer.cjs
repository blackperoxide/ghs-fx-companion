const fs=require('node:fs'),vm=require('node:vm'),assert=require('node:assert/strict');
const html=fs.readFileSync(__dirname+'/Studio.html','utf8');
const ui=Object.fromEntries([...html.matchAll(/id="([^"]+)"/g)].map(m=>[m[1],{value:"",selectedIndex:0}]));
const calls=[],memo=new Map();
const ledger={spent:0,held:0,available:0,cap:0,pending:null};
let allow=false;
const ctx={window:{},document:{querySelectorAll:()=>[]},preview:false,$:k=>ui[k],mode:"cover",
   confirm:()=>allow,localStorage:{getItem:k=>memo.get(k),setItem:(k,v)=>memo.set(k,v)},
   request:async(path,d)=>{
     calls.push(path);
     if(path==='/producer')return {budget:ledger,claude:true};
     if(path==='/advise')return {direction:'Keep snare'};
     if(path==='/budget')return {...ledger,available:2,cap:2};
     throw Error(path);
   }};
ui.prompt.value='Drop D';
ui.notes.value='Pickup';
ui.priority.value='90';
ui.provider.value='Claude';
ui.instrumental.checked=true;
ui.strength.oninput=()=>{};
vm.runInNewContext(fs.readFileSync(__dirname+'/producer.js','utf8'),ctx);
function wav(bits,format=1) {
 const b=Buffer.alloc(44+bits/4);
 b.write('RIFF');b.writeUInt32LE(b.length-8,4);b.write('WAVEfmt ',8);b.writeUInt32LE(16,16);
 b.writeUInt16LE(format,20);b.writeUInt16LE(1,22);b.writeUInt32LE(16000,24);
 b.writeUInt32LE(16000*bits/8,28);b.writeUInt16LE(bits/8,32);b.writeUInt16LE(bits,34);
 b.write('data',36);b.writeUInt32LE(bits/4,40);
 if(format===3)b.writeFloatLE(.5,44);
 else if(bits===8){b[44]=192;b[45]=128;}
 else b[43+bits/8]=64;
 return new Blob([b]);
}
setImmediate(async()=>{
 for(const bits of [8,16,24,32,0]){
    await ctx.window.measureSource(bits?wav(bits):wav(32,3));
    assert.match(ui.sourceMeter.textContent,/Peak -6.0 dBFS · RMS -9.0 dBFS/);
 }
 await ctx.window.measureSource(new Blob(['invalid']));
 assert.match(ui.sourceMeter.textContent,/Could not/);
 ui.draft.onclick();
 assert.equal(ui.prompt.value,'Drop D');
 ui.useStrength.checked=true;ui.apply.onclick();
 assert.equal(ui.strength.value,'90');
 assert.match(ui.prompt.value,/Pickup/);
 ui.saveBrief.onclick();
 ui.prepare.onclick();
 await ui.ask.onclick();
 await ui.limit.onclick();
 assert.deepEqual(calls,['/producer']);
 allow=true;
 await ui.ask.onclick();
 assert.equal(ui.answer.value,'Keep snare');
 assert.notEqual(ui.prompt.value,ui.answer.value);
 ui.provider.value='Magica';ui.provider.onchange();
 assert.ok(ui.ask.hidden);
 await ui.ask.onclick();
 ui.cap.value='2';await ui.limit.onclick();
 assert.deepEqual(calls,['/producer','/advise','/budget']);
 console.log('Producer controls, consent, privacy routes and WAV fixtures passed.');
});
