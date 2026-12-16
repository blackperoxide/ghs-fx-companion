// Standalone DOM harness, no install required. Run with Node 18+.
const assert=require("node:assert/strict"), fs=require("node:fs"),vm=require("node:vm");
const html=fs.readFileSync(__dirname+"/Studio.html","utf8");
class Element {
 constructor(){this.value="";this.classList={toggle(){}};this.children=[]}
 append(...x){this.children.push(...x)}
 replaceChildren(...x){this.children=x}
 pause(){} removeAttribute(){} scrollIntoView(){}
 click(){return this.onclick()}
 setAttribute(k,v){this[k]=v}
 getContext(){return {fillRect(){}}}
}
const ui={};
for(const [,id] of html.matchAll(/id="([^"]+)"/g))ui[id]=new Element();
const calls=[];
const document={getElementById:id=>ui[id],createElement:()=>new Element(),addEventListener(){}};
async function fetch(url,opts){
 calls.push(url);
 return {ok:true,json:async()=>({busy:false,jobs:[]})}
}
vm.runInNewContext(html.split("<script>")[1].split("</script>")[0].replace("__SESSION__","live"),{document,fetch,URL,Blob,setInterval(){}});
setImmediate(async()=>{
 const e={preventDefault(){}};
 assert(!ui.go.disabled);
 await ui.form.onsubmit(e);
 assert.match(ui.notice.textContent,/Choose/);
 ui.text.click();assert(ui.source.hidden);
 ui.seconds.value="60";ui.steps.value="8";
 ui.soul.click();assert.match(ui.prompt.value,/Rhodes/);
 await Promise.all([ui.form.onsubmit(e),ui.form.onsubmit(e)]);
 assert.equal(calls.filter(x=>x==="/create").length,1);
 ui.cover.click();
 const file=new Blob(["sample"]);file.name="riff.wav";
 ui.choose.ondrop({...e,dataTransfer:{files:[file]}});
 assert.equal(ui.title.value,"riff");
 assert.equal(ui.player.hidden,false);
 ui.strength.value="75";ui.strength.oninput();assert.equal(ui.amount.textContent,"75%");
 await ui.form.onsubmit(e);
 assert.equal(calls.filter(x=>x==="/create").length,2);
 console.log("UI control checks passed");
});
