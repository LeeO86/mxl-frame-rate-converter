#pragma once
// The status page on / (SPECIFICATION §8): state, mode, timings, settings. Polls /api/v1/status.
namespace frc {

inline constexpr const char* kStatusPage = R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Frame Rate Converter</title>
<style>
:root{color-scheme:dark;--bg:#14161a;--panel:#1d2026;--line:#2c3038;--text:#e6e8eb;--muted:#9aa0a8;--ok:#3fb950;--warn:#d29922;--bad:#f85149;--accent:#58a6ff}
*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--text);font:14px/1.45 system-ui,sans-serif}
header{padding:14px 16px;border-bottom:1px solid var(--line);display:flex;gap:12px;align-items:center;flex-wrap:wrap}
h1{font-size:17px;margin:0;font-weight:600}.ver{color:var(--muted)}
main{display:grid;gap:12px;padding:16px;grid-template-columns:repeat(auto-fit,minmax(280px,1fr));max-width:1100px}
section{background:var(--panel);border:1px solid var(--line);border-radius:8px;padding:12px 14px}
h2{font-size:13px;text-transform:uppercase;letter-spacing:.05em;color:var(--muted);margin:0 0 8px}
dl{display:grid;grid-template-columns:auto 1fr;gap:4px 12px;margin:0}dt{color:var(--muted)}dd{margin:0;font-variant-numeric:tabular-nums;word-break:break-all}
.pill{display:inline-block;padding:1px 8px;border-radius:10px;font-size:12px;font-weight:600;background:var(--line)}
.ok{background:var(--ok);color:#000}.warn{background:var(--warn);color:#000}.bad{background:var(--bad);color:#000}
select,button{background:var(--bg);color:var(--text);border:1px solid var(--line);border-radius:6px;padding:4px 8px;font:inherit}
table{width:100%;border-collapse:collapse;font-size:12px}td{padding:3px 4px;border-top:1px solid var(--line);word-break:break-all}td:first-child{color:var(--muted)}
#msg{color:var(--muted)}
</style></head><body>
<header><h1>Frame Rate Converter</h1><span class="ver" id="ver"></span><span class="pill" id="health">…</span></header>
<main>
<section><h2>Input</h2><dl>
<dt>State</dt><dd><span class="pill" id="in_state">…</span> <span id="in_reason"></span></dd>
<dt>Label</dt><dd id="in_label"></dd><dt>Format</dt><dd id="in_format"></dd>
<dt>Grains</dt><dd id="in_grains"></dd><dt>Age of newest</dt><dd id="in_lat"></dd><dt>Flow</dt><dd id="in_flow"></dd></dl></section>
<section><h2>Converter</h2><dl>
<dt>Conversion</dt><dd id="conv"></dd>
<dt>Mode</dt><dd><select id="mode"><option>motion</option><option>blend</option><option>nearest</option></select> <span id="eff"></span></dd>
<dt>GPU</dt><dd id="gpu"></dd><dt>Delay</dt><dd id="delay"></dd><dt>Deinterlace</dt><dd id="deint"></dd>
<dt>ms per picture</dt><dd id="ms"></dd><dt>Interpolated</dt><dd id="interp"></dd><dt>Copied</dt><dd id="copied"></dd>
<dt>Late → blend</dt><dd id="late"></dd><dt>Pairs missing</dt><dd id="missing"></dd></dl><p id="msg"></p></section>
<section><h2>Output</h2><dl>
<dt>Format</dt><dd id="out_fmt"></dd><dt>Rate setting</dt><dd><select id="rate"><option>23.98</option><option>24</option><option>25</option><option>29.97</option><option>30</option><option>50</option><option>59.94</option><option>60</option></select> <span id="rate_msg"></span></dd><dt>Writing</dt><dd id="out_w"></dd><dt>Frames</dt><dd id="out_f"></dd>
<dt>Repeated</dt><dd id="out_r"></dd><dt>Late</dt><dd id="out_l"></dd><dt>Domain</dt><dd id="out_d"></dd><dt>Flow</dt><dd id="out_fl"></dd></dl></section>
<section><h2>NMOS</h2><dl>
<dt>Registry</dt><dd id="nm_reg"></dd><dt>Registered</dt><dd id="nm_up"></dd><dt>Activations</dt><dd id="nm_act"></dd><dt>Node</dt><dd id="nm_node"></dd></dl></section>
<section style="grid-column:1/-1"><h2>Settings</h2><table id="cfg"></table></section>
</main>
<script>
const $=id=>document.getElementById(id);
const cls={running:'ok',holding:'warn',waiting:'warn',not_routed:'',no_signal:'bad',format_mismatch:'bad'};
function set(id,v){$(id).textContent=v}
async function poll(){
 try{
  const s=await (await fetch('api/v1/status')).json();
  set('ver',s.version);const h=$('health');h.textContent=s.ready?'ready':s.live?'live':'stale';h.className='pill '+(s.ready?'ok':s.live?'warn':'bad');
  const i=s.input;const p=$('in_state');p.textContent=i.state;p.className='pill '+(cls[i.state]||'');
  set('in_reason',i.reason);set('in_label',i.label);set('in_format',i.format);set('in_grains',i.grains+' (resyncs '+i.resyncs+')');
  set('in_lat',i.latency_ms.toFixed(1)+' ms');set('in_flow',i.route.enable?i.route.flow_id:'not routed');
  const c=s.converter;if(document.activeElement!==$('mode'))$('mode').value=c.mode;
  set('eff',c.mode_effective!==c.mode?'→ '+c.mode_effective+' ('+c.reason+')':'');set('gpu',c.gpu||'none (CPU blend)');set('conv',c.conversion||'—');set('delay',c.delay_ms+' ms');set('deint',c.deinterlace?c.deinterlace.replace('_',' ')+' ('+c.deinterlaced+' fields)':'— (progressive input)');
  set('ms','last '+c.ms_last.toFixed(1)+' · avg '+c.ms_avg.toFixed(1)+' · max '+c.ms_max.toFixed(1));
  set('interp',c.interpolated);set('copied',c.copied);set('late',c.fallback_late);set('missing',c.pairs_missing);
  const o=s.output;set('out_fmt',o.format+' v210');set('out_w',o.writing?'yes':'no');set('out_f',o.frames);set('out_r',o.repeated);set('out_l',o.late);set('out_d',o.domain_id);set('out_fl',o.flow_id);
  const n=s.nmos;set('nm_reg',n.enabled?(n.registry||'none'):'NMOS off');set('nm_up',n.enabled&&n.registry?(n.registered?'yes':'no'):'—');set('nm_act',n.activations);set('nm_node',n.node_id);
 }catch(e){const h=$('health');h.textContent='offline';h.className='pill bad'}
}
async function loadCfg(){
 const c=await (await fetch('api/v1/config')).json();
 $('cfg').innerHTML='';
 for(const k of c.settings){if(k.key==='FRC_OUTPUT_RATE'){$('rate').value=k.value;$('rate').disabled=!k.editable;$('rate').title=k.editable?'':'set by the environment'}
  const r=document.createElement('tr');
  for(const t of [k.key,k.value,k.source+' · '+k.apply]){const d=document.createElement('td');d.textContent=t;r.appendChild(d)}
  $('cfg').appendChild(r)}
}
$('mode').onchange=async e=>{
 const r=await fetch('api/v1/config',{method:'PUT',headers:{'Content-Type':'application/json'},body:JSON.stringify({FRC_MODE:e.target.value})});
 set('msg',r.ok?'Mode saved.':'Mode not saved: '+((await r.json()).error||r.status));loadCfg();
};
$('rate').onchange=async e=>{
 const r=await fetch('api/v1/config',{method:'PUT',headers:{'Content-Type':'application/json'},body:JSON.stringify({FRC_OUTPUT_RATE:e.target.value})});
 set('rate_msg',r.ok?'saved: takes effect after a restart':'not saved: '+((await r.json()).error||r.status));loadCfg();
};
poll();loadCfg();setInterval(poll,1000);
</script></body></html>
)HTML";

}  // namespace frc
