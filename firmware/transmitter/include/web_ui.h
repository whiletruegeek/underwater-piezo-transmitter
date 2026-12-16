#pragma once
#include <pgmspace.h>
// Single-page phone UI served by the transmitter at http://192.168.4.1/
static const char WebPage[] PROGMEM = R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Piezo Modem</title>
<style>
:root{--bg:#f4f5f7;--card:#fff;--ink:#1c2230;--mute:#667085;--line:#dde1e7;--ok:#1a7f37;--bad:#c0362c;--acc:#2458d6;--warn:#b26b00}
@media (prefers-color-scheme:dark){:root{--bg:#0f1218;--card:#181c25;--ink:#e8ebf1;--mute:#98a2b3;--line:#2a303c;--ok:#4cc26a;--bad:#ff6b5e;--acc:#6c9bff;--warn:#f0b24a}}
*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--ink);font:15px/1.4 system-ui,-apple-system,Segoe UI,Roboto,sans-serif}
main{max-width:760px;margin:0 auto;padding:12px 16px 40px}
h1{font-size:20px;margin:6px 0 2px}h2{font-size:15px;margin:0 0 10px;text-transform:uppercase;letter-spacing:.04em;color:var(--mute)}
.sub{color:var(--mute);font-size:13px;margin-bottom:12px}
section{background:var(--card);border:1px solid var(--line);border-radius:12px;padding:14px;margin:12px 0}
.grid{display:grid;grid-template-columns:1fr 1fr;gap:12px}@media(max-width:520px){.grid{grid-template-columns:1fr}}
.kv{display:flex;justify-content:space-between;gap:8px;padding:3px 0;border-bottom:1px dashed var(--line);font-size:14px}.kv:last-child{border:0}
.kv b{font-weight:600;font-variant-numeric:tabular-nums;text-align:right}
.pill{display:inline-block;padding:2px 8px;border-radius:99px;font-size:12px;font-weight:600;border:1px solid currentColor}
.ok{color:var(--ok)}.bad{color:var(--bad)}.warn{color:var(--warn)}.mute{color:var(--mute)}
label{display:block;font-size:13px;color:var(--mute);margin:8px 0 4px}
textarea{width:100%;padding:9px;border:1px solid var(--line);border-radius:8px;background:var(--bg);color:var(--ink);font:13px/1.4 ui-monospace,Consolas,monospace}
summary{cursor:pointer;color:var(--mute);font-size:13px;margin-top:10px}
select,input[type=number],input[type=text]{width:100%;padding:9px;border:1px solid var(--line);border-radius:8px;background:var(--bg);color:var(--ink);font-size:15px}
.row{display:flex;gap:8px;flex-wrap:wrap}.row>*{flex:1 1 120px}
.checks{display:flex;gap:6px;flex-wrap:wrap}.checks label{display:flex;align-items:center;gap:4px;margin:0;padding:6px 10px;border:1px solid var(--line);border-radius:8px;color:var(--ink)}
button{padding:11px 14px;border-radius:9px;border:1px solid var(--line);background:var(--bg);color:var(--ink);font-size:15px;font-weight:600;cursor:pointer}
button.primary{background:var(--acc);border-color:var(--acc);color:#fff}button.danger{color:var(--bad)}
.btns{display:flex;gap:8px;flex-wrap:wrap;margin-top:12px}.btns button{flex:1 1 140px}
.bar{height:8px;background:var(--line);border-radius:99px;overflow:hidden;margin-top:6px}.bar i{display:block;height:100%;background:var(--acc);width:0}
#msg{min-height:20px;font-size:14px;margin-top:10px}
table{width:100%;border-collapse:collapse;font-size:13px;font-variant-numeric:tabular-nums}th,td{padding:4px 6px;border-bottom:1px solid var(--line);text-align:right}th:first-child,td:first-child{text-align:left}
tr.pass td{color:var(--ok);font-weight:600}.scroll{max-height:320px;overflow:auto}
pre{margin:0;font-size:11px;line-height:1.35;white-space:pre-wrap;word-break:break-all;max-height:300px;overflow:auto}
.hint{font-size:12px;color:var(--mute);margin-top:8px}
.note{border:1px solid var(--line);border-left:4px solid var(--mute);border-radius:8px;padding:10px 12px;margin:0 0 12px;font-size:14px}
.lt{position:fixed;inset:0;z-index:9;background:#05070b;color:#fff;display:flex;flex-direction:column;align-items:center;padding:14px 16px 18px;gap:10px;overflow-x:hidden;overflow-y:auto}
.lt[hidden]{display:none}
.ltTop{width:100%;max-width:640px;display:flex;justify-content:space-between;align-items:center}
.ltTop button{background:#1b2230;color:#fff;border-color:#2c3648}
#ltState{font-size:clamp(22px,6vw,38px);font-weight:800;letter-spacing:.06em}
.ltRing{position:relative;width:min(62vmin,340px);aspect-ratio:1;border-radius:50%;border:10px solid #2fd16b;display:flex;align-items:center;justify-content:center;transition:border-color .25s}
.ltRing.ping::after{content:"";position:absolute;inset:-10px;border-radius:50%;border:6px solid #2fd16b;animation:ltRipple .7s ease-out forwards}
@keyframes ltRipple{from{transform:scale(1);opacity:.9}to{transform:scale(1.28);opacity:0}}
.ltRing.lost{border-color:#ff3b30;animation:ltBlink 1s steps(2,start) infinite}
@keyframes ltBlink{to{border-color:#5a1410}}
.ltCore{text-align:center}#ltBig{font-size:clamp(40px,14vmin,84px);font-weight:800;font-variant-numeric:tabular-nums;line-height:1}#ltSmall{font-size:16px;opacity:.75;margin-top:6px}
.ltBars{display:flex;gap:8px;align-items:flex-end;height:54px}.ltBars i{width:18px;border-radius:3px;background:#2a3140}
.ltBars i:nth-child(1){height:25%}.ltBars i:nth-child(2){height:50%}.ltBars i:nth-child(3){height:75%}.ltBars i:nth-child(4){height:100%}.ltBars i.on{background:#2fd16b}
.ltStats{display:flex;gap:18px;flex-wrap:wrap;justify-content:center;font-size:16px;font-variant-numeric:tabular-nums;opacity:.9}
#ltChart{width:100%;max-width:640px;height:150px;background:#0c111a;border-radius:10px}
.ltNote{font-size:12px;opacity:.6;text-align:center;max-width:640px}
.note b{display:block;margin-bottom:2px}.note.ok{border-left-color:var(--ok)}.note.bad{border-left-color:var(--bad)}.note:empty{display:none}
</style></head><body><main>
<h1>Piezo modem</h1><div class="sub" id="code">connecting...</div>
<div class="grid">
<section><h2>Transmitter</h2><div id="tx"></div></section>
<section><h2>Receiver</h2><div id="rx"></div><div class="bar"><i id="prog"></i></div></section>
</div>
<section><h2>Calibration</h2>
<div id="result" class="note"></div>
<label>Run</label><select id="kind"><option value="3">Frequency sweep + symbol timing</option><option value="1">Frequency sweep only</option><option value="2">Symbol timing only</option></select>
<div class="row"><div><label>Frames per symbol length</label><select id="frames"><option>10</option><option selected>25</option><option>50</option></select></div>
<div><label>Silent windows</label><input id="silent" type="number" min="0" max="50" value="20"></div></div>
<label>Symbol lengths (ms)</label><div class="checks" id="durs"></div>
<div class="btns"><button class="primary" onclick="begin()">Start calibration</button><button class="danger" onclick="act('abort')">Abort</button></div>
<div class="btns"><button onclick="act('wake')">Wake receiver (sound)</button><button onclick="act('release')">Release receiver (radio off)</button></div>
<div class="hint">The receiver's radio is off while it listens. Wake it with the sound button, or hold its BOOT button for 3 s. After a successful calibration it goes back to listening by itself within 15 s.</div>
<div id="msg"></div></section>
<section><h2>Air test</h2>
<div class="row"><div><label>Frames</label><input id="count" type="number" min="1" max="500" value="10"></div>
<div><label>Gap (ms)</label><input id="gap" type="number" min="300" max="10000" value="1000"></div>
<div><label>Payload (hex, blank = random)</label><input id="payload" type="text" maxlength="4" placeholder="random"></div></div>
<div class="btns"><button class="primary" onclick="test()">Send test frames</button><button onclick="act('stoptest')">Stop</button></div>
<div class="hint">The receiver blinks three times for each frame it decodes. It reports its count the next time it wakes.</div></section>
<section><h2>Wi-Fi link test</h2>
<div class="btns"><button class="primary" onclick="linkStart()">Start link test</button></div>
<div class="hint">Full screen: checks the Wi-Fi link between this phone and the transmitter four times a second and shows it, so you can film the signal dying underwater. Data can be saved as CSV at the end.</div></section>
<section><h2>Eyes</h2>
<div class="btns" id="eyebtns"></div>
<div class="hint">Each button sends one sound command. The receiver must be listening (radio off), so release it first if it is linked.</div></section>
<section><h2>Frequency sweep</h2><div id="freqNote" class="mute">No sweep in the log yet.</div><div class="scroll"><table id="freq"></table></div></section>
<section><h2>Symbol timing</h2><div id="timNote" class="mute">No timing search in the log yet.</div><table id="tim"></table></section>
<section><h2>Events</h2><div id="events" class="mute">-</div></section>
<section><h2>Log</h2><pre id="log"></pre></section>
</main>
<div id="lt" class="lt" hidden>
<div class="ltTop"><span id="ltState">CONNECTING</span><button onclick="linkStop()">Exit</button></div>
<div class="ltRing" id="ltRing"><div class="ltCore"><div id="ltBig">--</div><div id="ltSmall">signal, dBm</div></div></div>
<div class="ltBars" id="ltBars"><i></i><i></i><i></i><i></i></div>
<div class="ltStats"><span id="ltRtt">reply -- ms</span><span id="ltDrops">0 drops</span><span id="ltTime">0:00</span></div>
<canvas id="ltChart"></canvas>
<div class="btns" style="width:100%;max-width:640px"><button onclick="linkCsv()">Save data (CSV)</button></div>
<div class="ltNote">Signal = how strongly the transmitter hears this phone. Lost = no reply for 1.5 s. Keep the screen awake while filming (screen timeout in the phone settings).</div>
</div>
<script>
const D=[24,16,12,8,6];let since=0,lines=[],tx={};
const WHY={BAD_ANALOG:'The receiver input was overloaded while everything should have been quiet: strong mains hum, a loose piezo wire, or a hand on the disc. Check both piezo wires at the receiver, keep hands off, then run again.',
NO_PAIR_SOME_TOO_LOUD:'Some tones were too loud for the receiver to measure (marked "too loud" in the table) and no usable pair was left. Move the discs further apart, then run again.',
TOO_LOUD:'The chosen tones clipped the receiver input. Move the discs further apart, then run again.',
CLIPPING:'The receiver input clipped during the timing test: the tones are too loud, or a wire or the disc was touched. Move the discs apart, keep hands off, then run again.',
NO_STABLE_PAIR:'Fewer than two tones arrived strong and steady enough. Bring the discs closer or line them up better, then run again.',
BURST_CHECK:'The chosen tones were not steady in the short-burst check. Keep the discs still, or change their position, then run again.',
NO_PASSING_DURATION:'The tones were found, but no symbol length decoded every frame: the signal is too weak or the background too noisy. Bring the discs closer or reduce noise.',
FALSE_DETECTIONS:'The receiver detected frames during silence. There is too much noise in the tone band for a safe calibration.',
BASELINE_HEALTH:'The receiver input was disturbed during the silence measurement. Keep hands off and run again.',
ADC_HEALTH:'The receiver lost audio samples during the run. Run again.',
CANCELLED:'The run was stopped.',PEER_PROFILE_MISMATCH:'The two boards hold different frequency profiles. Run the frequency sweep again.',
NO_FREQUENCY_PROFILE:'No frequency profile is saved yet. Run the frequency sweep first.'};
const LINKWHY='The radio link between the two boards dropped during the run. Keep both boards above water and within a few metres, then run again.';
let EYES=[],noise=null;
function esc(s){return String(s).replace(/[&<>"]/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;'}[c]))}
async function loadEyes(){
  try{EYES=await(await fetch('/eyes')).json()}catch(e){EYES=[]}
  $('eyebtns').innerHTML=EYES.map((n,i)=>`<button onclick="call('/eye?e=${i}')">${esc(n)}</button>`).join('');
}
document.getElementById('durs').innerHTML=D.map((d,i)=>`<label><input type="checkbox" value="${1<<i}" checked> ${d}</label>`).join('');
const $=id=>document.getElementById(id);
const kv=(k,v,c='')=>`<div class="kv"><span>${k}</span><b class="${c}">${v}</b></div>`;
const f=l=>Object.fromEntries(l.replace(/^(RX|TX) /,'').split(';').filter(x=>x.includes('=')).map(x=>[x.slice(0,x.indexOf('=')),x.slice(x.indexOf('=')+1)]));
function say(t,ok){$('msg').innerHTML=`<span class="${ok?'ok':'bad'}">${t}</span>`}
async function call(u){try{const r=await fetch(u);const j=await r.json();say(j.msg,j.ok)}catch(e){say('no response from transmitter',false)}}
function act(a){if(a==='abort'&&!confirm('Abort the running calibration?'))return;call('/'+a)}
function begin(){let m=0;document.querySelectorAll('#durs input:checked').forEach(c=>m|=+c.value);
 if(!m){say('choose at least one symbol length',false);return}
 call(`/begin?kind=${$('kind').value}&frames=${$('frames').value}&mask=${m}&silent=${$('silent').value}`)}
function test(){call(`/test?count=${$('count').value}&gap=${$('gap').value}&payload=${encodeURIComponent($('payload').value.trim())}`)}
// ---------- Wi-Fi link test (PZ048): full-screen live check of phone <-> transmitter ----------
let lt=null;
function linkStart(){
  lt={t0:performance.now(),last:0,wasOk:false,drops:0,data:[],busy:false,rssi:null,rtt:null,lostSince:0};
  $('lt').hidden=false;linkPing();lt.ping=setInterval(linkPing,250);lt.draw=setInterval(linkDraw,100);linkDraw();
}
function linkStop(){if(!lt)return;clearInterval(lt.ping);clearInterval(lt.draw);$('lt').hidden=true;lastLink=lt;lt=null}
let lastLink=null;
async function linkPing(){
  if(!lt||lt.busy)return;const L=lt;L.busy=true;const t=performance.now();const ac=new AbortController();const to=setTimeout(()=>ac.abort(),900);
  try{const r=await fetch('/ping?'+Date.now(),{signal:ac.signal,cache:'no-store'});const j=await r.json();
    const rtt=performance.now()-t;L.last=performance.now();L.rtt=rtt;L.rssi=j.rssi&&j.rssi.length?Math.max(...j.rssi):null;
    L.data.push({t:(t-L.t0)/1000,ok:1,rssi:L.rssi,rtt:Math.round(rtt)});const g=$('ltRing');g.classList.remove('ping');void g.offsetWidth;g.classList.add('ping');}
  catch(e){L.data.push({t:(t-L.t0)/1000,ok:0,rssi:null,rtt:null})}
  finally{clearTimeout(to);L.busy=false;if(L.data.length>4800)L.data.splice(0,L.data.length-4800)}
}
function bars(r){return r==null?0:r>=-55?4:r>=-67?3:r>=-75?2:r>=-85?1:0}
function linkDraw(){
  if(!lt)return;const now=performance.now(),ok=lt.last>0&&now-lt.last<1500;
  if(lt.wasOk&&!ok){lt.drops++;lt.lostSince=now}
  if(!lt.wasOk&&!ok&&!lt.lostSince)lt.lostSince=now;
  if(ok)lt.lostSince=0;lt.wasOk=ok;
  const g=$('ltRing');g.classList.toggle('lost',!ok);
  $('ltState').textContent=ok?'CONNECTED':lt.last?'SIGNAL LOST':'CONNECTING';$('ltState').style.color=ok?'#2fd16b':'#ff3b30';
  $('ltBig').textContent=ok?(lt.rssi!=null?lt.rssi:'--'):((now-lt.lostSince)/1000).toFixed(1)+' s';
  $('ltSmall').textContent=ok?'signal, dBm':'without Wi-Fi';
  const b=ok?bars(lt.rssi):0;document.querySelectorAll('#ltBars i').forEach((e,i)=>e.classList.toggle('on',i<b));
  $('ltRtt').textContent='reply '+(ok&&lt.rtt!=null?Math.round(lt.rtt):'--')+' ms';
  $('ltDrops').textContent=lt.drops+(lt.drops===1?' drop':' drops');
  const s=Math.floor((now-lt.t0)/1000);$('ltTime').textContent=Math.floor(s/60)+':'+String(s%60).padStart(2,'0');
  chart(now);
}
function chart(now){
  const c=$('ltChart'),dpr=window.devicePixelRatio||1,W=c.clientWidth,H=c.clientHeight;if(!W)return;
  if(c.width!==Math.round(W*dpr)){c.width=Math.round(W*dpr);c.height=Math.round(H*dpr)}
  const x=c.getContext('2d');x.setTransform(dpr,0,0,dpr,0,0);x.clearRect(0,0,W,H);
  const span=30,tNow=(now-lt.t0)/1000,t0=tNow-span,lo=-100,hi=-20,px=t=>(t-t0)/span*W,py=r=>H-6-(r-lo)/(hi-lo)*(H-12);
  x.strokeStyle='#1d2533';x.lineWidth=1;x.font='11px system-ui';x.fillStyle='#6b778a';
  for(const r of [-90,-70,-50,-30]){x.beginPath();x.moveTo(0,py(r));x.lineTo(W,py(r));x.stroke();x.fillText(r+' dBm',4,py(r)-3)}
  // lost spans: from the first failed check to the next reply (or now), shaded red
  x.fillStyle='rgba(255,59,48,.35)';let from=null;
  for(const d of lt.data){if(!d.ok){if(from===null)from=d.t}else if(from!==null){if(d.t>=t0)x.fillRect(px(Math.max(from,t0)),0,px(d.t)-px(Math.max(from,t0)),H);from=null}}
  if(from!==null)x.fillRect(px(Math.max(from,t0)),0,W-px(Math.max(from,t0)),H);
  x.strokeStyle='#2fd16b';x.lineWidth=2.5;x.beginPath();let pen=false;
  for(const d of lt.data){if(d.t<t0)continue;if(d.ok&&d.rssi!=null){const X=px(d.t),Y=py(Math.max(lo,Math.min(hi,d.rssi)));pen?x.lineTo(X,Y):x.moveTo(X,Y);pen=true}else pen=false}
  x.stroke();
}
function linkCsv(){
  const L=lt||lastLink;if(!L)return;const rows=['seconds,connected,signal_dbm,reply_ms'].concat(L.data.map(d=>[d.t.toFixed(2),d.ok,d.rssi??'',d.rtt??''].join(',')));
  const a=document.createElement('a');a.href=URL.createObjectURL(new Blob([rows.join('\n')],{type:'text/csv'}));
  a.download='wifi-link-test.csv';document.body.appendChild(a);a.click();a.remove();
}
async function status(){if(lt)return;try{const s=await(await fetch('/status')).json();tx=s.tx;
 $('code').textContent=`${s.tx.code} · board ${s.tx.board}`;
 $('tx').innerHTML=kv('Drive',s.tx.drive+(s.tx.driveTest==='NOT_APPLICABLE'?'':' · self-test '+s.tx.driveTest),s.tx.driveTest==='FAIL'?'bad':'')+kv('Frequency profile',s.tx.profile)+kv('Tones',s.tx.f0?`${s.tx.f0} / ${s.tx.f1} Hz`:'none')+
  kv('Symbol timing',s.tx.symbolMs?`${s.tx.symbolMs} ms (${s.tx.timing})`:'none',s.tx.usable?'ok':'warn')+
  kv('Activity',s.tx.running?'calibrating':s.tx.testRemaining?`testing, ${s.tx.testRemaining} left`:'idle')+kv('Test frames sent',s.tx.testSent);
 const r=s.rx,link=r.linked;
 $('rx').innerHTML=kv('Radio',link?'<span class="pill ok">linked</span>':'<span class="pill mute">off / not linked</span>')+
  kv('State',link?r.state:'LISTEN (assumed)')+kv('Frequency profile',link?r.profile:'-',link&&r.profile!==s.tx.profile?'bad':'')+
  kv('Timing',link?r.timing:'-',link&&r.timing!==s.tx.timing?'bad':'')+kv('Progress',r.total?`${r.done} / ${r.total}`:'-')+
  kv('Input',noise?`hum ${(+noise.RMS).toFixed(0)} RMS · ${(100*noise.CLIP/noise.SAMPLES).toFixed(1)}% clipped`:'-',noise?(+noise.CLIP>0?'bad':+noise.RMS>1000?'warn':'ok'):'');
 $('prog').style.width=r.total?(100*r.done/r.total)+'%':'0';
 if(s.logNext!==since)await log();}catch(e){$('code').textContent='transmitter not reachable'}}
async function log(){const j=await(await fetch('/log?since='+since)).json();since=j.next;lines=lines.concat(j.lines).slice(-400);render()}
function render(){
 $('log').textContent=lines.slice(-80).join('\n');$('log').scrollTop=1e9;
 let fr=[],tr=[],ev=[],saved=null,start=-1,tstart=-1,done=null,job=-1;
 lines.forEach((l,i)=>{if(l.includes('EVENT=JOB_START')){job=i;done=null}if(l.includes('EVENT=SESSION_DONE'))done=f(l);if(l.includes('NOISE_CHECK;'))noise=f(l)});
 const box=$('result');
 if(done){const ok=done.RESULT==='PASS';box.className='note '+(ok?'ok':'bad');
  box.innerHTML=ok?'<b>Last calibration: saved</b>'+(done.NEXT==='LISTEN_IN_15_S'?`Tones ${tx.f0} / ${tx.f1} Hz, symbol ${done.SYMBOL_MS} ms. The receiver goes back to listening by itself within 15 s.`:`Tones ${tx.f0} / ${tx.f1} Hz. Run the symbol timing next.`)
   :`<b>Last calibration: failed (${done.REASON})</b>`+(WHY[done.REASON]||(/LINK|ACK|REQUEST|REVEAL|FINISH|COMMIT/.test(done.REASON)?LINKWHY:'See the events below.'));}
 else if(job>=0&&tx.running){box.className='note';box.innerHTML='<b>Calibration running</b>Keep hands off the discs and wires.';}
 else{box.className='note';box.innerHTML='';}
 lines.forEach((l,i)=>{if(l.includes('EVENT=CAL_START'))start=i;if(l.includes('EVENT=TIMING_START'))tstart=i});
 lines.forEach((l,i)=>{const x=f(l);if(l.includes('SUMMARY;')&&x.HZ&&i>start)fr.push(x);if(l.includes('SUMMARY;')&&x.SYMBOL_MS&&i>tstart)tr.push(x);
  if(l.includes('EVENT=SAVED_CANDIDATE')&&i>start)saved=x;if(l.includes('EVENT='))ev.push(l)});
 if(fr.length){$('freqNote').innerHTML=saved?`Saved <b>${saved.F0} / ${saved.F1} Hz</b> as profile ${saved.PROFILE}`:'Latest sweep (no pair saved)';
  $('freq').innerHTML='<tr><th>Hz</th><th>min</th><th>max</th><th>noise</th><th>SNR</th><th>pass</th></tr>'+fr.map(x=>`<tr class="${x.PASS==='1'?'pass':''}"><td>${x.HZ}</td><td>${(+x.MIN).toFixed(1)}</td><td>${(+x.MAX).toFixed(1)}</td><td>${(+x.NOISE).toFixed(1)}</td><td>${(+x.SNR).toFixed(1)}</td><td>${x.PASS==='1'?'yes':+x.LOUD?'too loud':''}</td></tr>`).join('')}
 if(tr.length){$('timNote').textContent='Latest timing search';
  $('tim').innerHTML='<tr><th>Symbol</th><th>exact</th><th>bit err</th><th>extra</th><th>min margin</th><th>pass</th></tr>'+tr.map(x=>`<tr class="${x.PASS==='1'?'pass':''}"><td>${x.SYMBOL_MS} ms</td><td>${x.EXACT}/${x.FRAMES}</td><td>${x.BIT_ERRORS}</td><td>${x.EXTRA}</td><td>${(+x.MIN_MARGIN).toFixed(3)}</td><td>${x.PASS==='1'?'yes':''}</td></tr>`).join('')}
 $('events').innerHTML=ev.slice(-12).reverse().map(l=>`<div class="kv"><span>${l.replace(/;LOGCRC=\w+/,'').replace(/;/g,' · ')}</span></div>`).join('')||'-'}
loadEyes();
status();setInterval(status,1000);
</script></body></html>)HTML";
