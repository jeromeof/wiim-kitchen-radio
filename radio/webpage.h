// The page served by webadmin.cpp
#pragma once

static const char PAGE_HTML[] = R"HTML(<!doctype html><html><head><meta charset=utf-8>
<meta name=viewport content="width=device-width,initial-scale=1"><title>Kitchen radio</title><style>
body{font:16px system-ui,sans-serif;margin:0;padding:16px;max-width:640px;margin:auto;background:#10131a;color:#eee}
h2{color:#ffc629;margin:20px 0 8px}.s{background:#2a303b;border-radius:10px;padding:10px;margin:8px 0;display:flex;gap:10px}
canvas{width:64px;height:64px;border-radius:6px;background:#161a21;flex:none}.f{flex:1;min-width:0}
input,select{font:inherit;width:100%;box-sizing:border-box;padding:7px;margin:2px 0;border-radius:6px;border:1px solid #555;background:#161a21;color:#eee}
button,label.b{font:inherit;padding:7px 11px;margin:4px 4px 0 0;border-radius:6px;border:0;background:#3a4252;color:#eee;display:inline-block}
button.go{background:#1f7a45}label.b input{display:none}#note{position:sticky;bottom:0;padding:10px 0;background:#10131a;color:#ffc629}
</style></head><body><h2>Radio stations</h2><div id=list></div>
<button onclick=add()>Add a station</button><button class=go onclick=save()>Save stations</button><button onclick=reset()>Restore the originals</button>
<p>Or edit them in a spreadsheet: one station a row, in the order they appear. Keep the picture column as it is to keep the pictures.</p>
<button onclick=download()>Download CSV</button><label class=b>Upload CSV<input type=file accept=".csv,text/csv" onchange="importCsv(this)"></label>
<h2>Wi-Fi networks</h2><p>The radio joins whichever of these is in range. Passwords are sent unencrypted over this network.</p><div id=nets></div>
<input id=ssid placeholder="Network name" maxlength=32><input id=pass type=password placeholder="Password" maxlength=64>
<button class=go onclick=addNet()>Remember this network</button><h2>Voice</h2><p id=keyState></p>
<input id=key type=password placeholder="New OpenRouter key (leave empty to keep the current one)" autocomplete=off>
<p>Get a key at openrouter.ai and give it a spending limit. It is stored on the radio only.</p>
<input id=city placeholder="Town for the weather, such as Leeds, GB"><p>Speaking voice</p><select id=speech></select>
<button class=go onclick=saveVoice()>Save voice settings</button><div id=note></div><script>
let S=[];const $=i=>document.getElementById(i),note=t=>$('note').textContent=t;
const post=(u,body,type)=>fetch(u,{method:'POST',headers:Object.assign({'X-Radio':'1'},type?{'Content-Type':type}:{}),body});
const el=(tag,props,...kids)=>{const e=Object.assign(document.createElement(tag),props);e.append(...kids);return e};
async function picture(c,l){const x=c.getContext('2d');x.clearRect(0,0,96,96);if(!l)return;
 const r=await fetch('/logo?l='+encodeURIComponent(l));if(!r.ok)return;const b=new Uint8Array(await r.arrayBuffer()),d=x.createImageData(96,96);
 for(let i=0;i<9216;i++){const v=b[2*i]|b[2*i+1]<<8;d.data.set([(v>>11)*255/31,(v>>5&63)*255/63,(v&31)*255/31,255],i*4)}x.putImageData(d,0,0)}
async function upload(s,file,c){const img=await createImageBitmap(file),x=c.getContext('2d'),side=Math.min(img.width,img.height);
 x.fillStyle='#fff';x.fillRect(0,0,96,96);x.drawImage(img,(img.width-side)/2,(img.height-side)/2,side,side,0,0,96,96);
 const d=x.getImageData(0,0,96,96).data;let bin='';for(let i=0;i<9216;i++){const v=(d[4*i]>>3)<<11|(d[4*i+1]>>2)<<5|d[4*i+2]>>3;bin+=String.fromCharCode(v&255,v>>8)}
 const id=Math.random().toString(36).slice(2,10);const r=await post('/logo?id='+id,btoa(bin),'text/plain');
 if(r.ok){s.l='f:'+id;draw();note('Picture added. Press Save stations to keep it.')}else note('That picture was not accepted')}
function move(i,by){const j=i+by;if(j<0||j>=S.length)return;[S[i],S[j]]=[S[j],S[i]];draw()}
function draw(){$('list').replaceChildren(...S.map((s,i)=>{const c=el('canvas',{width:96,height:96});
 if(s.pix)c.getContext('2d').drawImage(s.pix,0,0);else picture(c,s.l);
 const name=el('input',{value:s.n,placeholder:'Name',maxLength:40,oninput:e=>s.n=e.target.value}),
 url=el('input',{value:s.u,placeholder:'Stream address (http...)',maxLength:300,oninput:e=>s.u=e.target.value}),
 file=el('input',{type:'file',accept:'image/*',onchange:e=>upload(s,e.target.files[0],c)});
 return el('div',{className:'s'},c,el('div',{className:'f'},name,url,
  el('button',{textContent:'Up',onclick:()=>move(i,-1)}),el('button',{textContent:'Down',onclick:()=>move(i,1)}),
  el('label',{className:'b'},'Picture',file),el('button',{textContent:'No picture',onclick:()=>{s.l='';draw()}}),
  el('button',{textContent:'Remove',onclick:()=>{S.splice(i,1);draw()}})))}))}
function add(){if(S.length>=36)return note('36 is the most');S.push({n:'',u:'',l:''});draw();window.scrollBy(0,200)}
async function load(){S=await(await fetch('/stations')).json();draw()}
async function save(){const r=await post('/stations',JSON.stringify(S.map(s=>({n:s.n,u:s.u,l:s.l}))),'application/json');
 note(r.ok?'Saved: the radio is showing the new list':'Not saved: every station needs a name and an address starting http')}
async function reset(){if(!confirm('Replace your list with the original stations?'))return;await post('/reset');await load();note('Restored')}
async function nets(){const n=await(await fetch('/wifi')).json();$('nets').replaceChildren(...n.map(name=>el('div',{className:'s'},el('div',{className:'f'},name),
 el('button',{textContent:'Forget',onclick:async()=>{if(confirm('Forget '+name+'?')){await post('/wifi/forget',new URLSearchParams({ssid:name}));nets()}}}))))}
async function addNet(){const r=await post('/wifi/add',new URLSearchParams({ssid:$('ssid').value,pass:$('pass').value}));
 if(r.ok){$('ssid').value=$('pass').value='';nets();note('Remembered')}else note('Enter a network name')}
const quote=v=>'"'+v.replace(/"/g,'""')+'"';
function download(){const text='\ufeffname,address,picture\r\n'+S.map(s=>[s.n,s.u,s.l].map(quote).join(',')).join('\r\n')+'\r\n';
 el('a',{href:URL.createObjectURL(new Blob([text],{type:'text/csv'})),download:'radio-stations.csv'}).click()}
// commas, semicolons (some spreadsheets) or tabs, with quoted fields
function rows(text){text=text.replace(/^\ufeff/,'');const first=text.split(/\r?\n/)[0],sep=[',',';','\t'].sort((a,b)=>first.split(b).length-first.split(a).length)[0];
 const out=[];let row=[],v='',q=false;for(let i=0;i<text.length;i++){const c=text[i];
 if(q){if(c=='"'){if(text[i+1]=='"'){v+='"';i++}else q=false}else v+=c}else if(c=='"'&&!v)q=true;else if(c==sep){row.push(v);v=''}
 else if(c=='\n'){row.push(v);out.push(row);row=[];v=''}else if(c!='\r')v+=c}
 if(v||row.length){row.push(v);out.push(row)}return out}
async function importCsv(input){const file=input.files[0];input.value='';if(!file)return;const all=rows(await file.text());
 if(all.length&&!/^https?:/i.test((all[0][1]||'').trim()))all.shift();
 const list=all.map(r=>({n:(r[0]||'').trim(),u:(r[1]||'').trim(),l:(r[2]||'').trim()})).filter(s=>s.n||s.u);
 const bad=list.findIndex(s=>!s.n||!/^https?:\/\//i.test(s.u));
 if(!list.length||bad>=0||list.length>36)return note(list.length>36?'36 stations is the most':'Not read: each row needs a name, then an address starting http'+(bad>=0?' (row '+(bad+1)+')':''));
 for(const s of list)if(!s.l){const old=S.find(o=>o.u==s.u);if(old)s.l=old.l}
 S=list;draw();note(list.length+' stations read. Press Save stations to use them.')}
const VOICES=[['resembleai/chatterbox-turbo|default','Chatterbox (cheapest)'],['hexgrad/kokoro-82m|bf_emma','Kokoro - Emma, British'],
['hexgrad/kokoro-82m|bm_george','Kokoro - George, British'],['hexgrad/kokoro-82m|af_heart','Kokoro - Heart, American'],['google/gemini-3.8-flash-lite-tts|Kore','Google - Kore'],
['elevenlabs/eleven-flash-v2.5|george','ElevenLabs - George (quickest, costs more)'],['inworld/inworld-tts-2-flash|Abby','Inworld - Abby'],['x-ai/grok-voice-tts-1.0|eve','Grok - Eve']];
$('speech').replaceChildren(...VOICES.map(v=>el('option',{value:v[0],textContent:v[1]})));
async function voice(){const v=await(await fetch('/voice')).json();$('keyState').textContent=v.key?'A key is saved.':'No key yet: Talk will not work without one.';
 $('city').value=v.city;$('speech').value=v.speech}
async function saveVoice(){const r=await post('/voice',new URLSearchParams({key:$('key').value,city:$('city').value,speech:$('speech').value}));
 if(r.ok){$('key').value='';voice();note('Voice settings saved')}}
load();nets();voice();
</script></body></html>)HTML";
