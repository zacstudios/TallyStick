// Web pages. Everything shown is filled in with textContent, never as HTML.
#pragma once
#include <Arduino.h>

static const char CSS[] PROGMEM = R"~(
:root{color-scheme:light dark;--bg:#f4f5f7;--card:#fff;--fg:#15171a;--mut:#626a73;--line:#d9dde2;--acc:#1f5fd0;--off:#e6e9ed;--offt:#4d555e}
@media(prefers-color-scheme:dark){:root{--bg:#111315;--card:#1b1e21;--fg:#eef0f2;--mut:#9aa3ad;--line:#31363c;--acc:#5b93f5;--off:#2a2e33;--offt:#b4bcc5}}
*{box-sizing:border-box}[hidden]{display:none!important}
body{margin:0;background:var(--bg);color:var(--fg);font:16px/1.45 system-ui,sans-serif}
main{max-width:34rem;margin:0 auto;padding:1rem 1rem 3rem}
h1{font-size:1.15rem;margin:.2rem 0 1rem}h2{font-size:1rem;margin:0 0 .8rem}
section{background:var(--card);border:1px solid var(--line);border-radius:12px;padding:1rem;margin:0 0 1rem}
button,input,select,.btn{font:inherit;color:inherit;border:1px solid var(--line);border-radius:8px;padding:.65rem .8rem;background:var(--card);width:100%}
button,.btn{cursor:pointer;display:block;text-align:center;text-decoration:none}
button:focus-visible,input:focus-visible,select:focus-visible,a:focus-visible{outline:3px solid var(--acc);outline-offset:2px}
.go{background:#1f5fd0;border-color:#1f5fd0;color:#fff;font-weight:600}button:disabled{opacity:.5;cursor:default}
label.f{display:block;margin:.9rem 0}label.f>span{display:block;margin-bottom:.3rem}
label.c{display:flex;gap:.7rem;align-items:center;padding:.5rem 0}label.c input{width:1.3rem;height:1.3rem;margin:0;flex:none}
input[type=range]{padding:0;border:0;background:none;height:2rem}
.row{display:grid;grid-template-columns:1fr 1fr;gap:.6rem}small,.mut{color:var(--mut);font-size:.875rem}a{color:var(--acc)}
.bad{background:#b3261e;color:#fff;padding:.8rem;border-radius:8px}
)~";

static const char HOME[] PROGMEM = R"~(<!doctype html><html lang=en><meta charset=utf-8><meta name=viewport content="width=device-width,initial-scale=1"><title>TallyStick</title><link rel=stylesheet href=/style.css><style>
#hero{border-radius:12px;padding:1.4rem 1rem;text-align:center;margin-bottom:1rem;background:#1c2a63;color:#fff}
#hero b{display:block;font-size:2.6rem;line-height:1.1}#hero span{display:block}
#hero.live{background:#c4161c}#hero.preview{background:#0b7a34}#hero.off{background:#24282d}
#cams,#pick{display:grid;grid-template-columns:repeat(4,1fr);gap:.5rem}
#cams div{border-radius:8px;padding:.5rem .2rem;text-align:center;background:var(--off);color:var(--offt)}
#cams b{display:block;font-size:1.3rem}#cams small{color:inherit}
#cams .live{background:#c4161c;color:#fff}#cams .preview{background:#0b7a34;color:#fff}
#pick button{font-weight:600}#pick [aria-pressed=true]{background:#1f5fd0;border-color:#1f5fd0;color:#fff}
dl{display:grid;grid-template-columns:auto 1fr;gap:.35rem 1rem;margin:0}dt{color:var(--mut)}dd{margin:0;text-align:right;overflow-wrap:anywhere}
#msg{position:fixed;left:50%;bottom:1rem;transform:translateX(-50%);background:#15171a;color:#fff;border:1px solid #555;padding:.6rem 1rem;border-radius:8px}
</style><main><h1 id=title>TallyStick</h1>
<div id=hero role=status><span id=hcam></span><b id=htxt>Loading</b><span id=hsub></span></div>
<section><h2>All cameras</h2><div id=cams></div><p class=mut id=src style="margin:.8rem 0 0"></p></section>
<section><h2>This light's camera</h2><div id=pick></div>
<div class=row style="margin-top:.8rem"><button id=ident>Flash this light</button><a class=btn href=/tally>Use phone as tally</a></div>
<a class=btn href=/all style="margin-top:.6rem">All lights</a></section>
<section><h2>Display</h2>
<label class=f><span>Name on the screen</span><input id=name maxlength=16 placeholder="e.g. Stage left" autocomplete=off></label>
<label class=f><span>Brightness</span><input id=bright type=range min=70 max=255></label>
<label class=c><input type=checkbox id=dim>Dim the screen in standby</label>
<label class=c><input type=checkbox id=led>Red LED when live</label>
<label class=c><input type=checkbox id=flash>Flash the screen when going live</label>
<div id=bz hidden><label class=c><input type=checkbox id=beep>Beep when going live</label><p class=mut style="margin:.2rem 0 .6rem">Microphones near the camera may pick up the beep.</p><button id=tryb style="margin-bottom:.8rem">Try the beep</button></div>
<label class=c><input type=checkbox id=flip>Turn the screen upside down</label></section>
<section><h2>Battery</h2><label class=f style="margin-top:0"><span>Power saving</span><select id=eco><option value=1>On battery only<option value=2>Always<option value=0>Never</select></label><p class=mut style="margin:0">Dims standby and slows the light down to make the battery last longer.</p></section>
<section><h2>Switcher</h2>
<label class=f><span>Osee IP address</span><input id=ip inputmode=decimal placeholder="Find automatically" autocomplete=off></label>
<label class=c><input type=checkbox id=keys>Also go red for PIP, keys and MultiSource</label>
<label class=f><span>Input numbering</span><select id=num><option value=0>Automatic<option value=1>Camera 1 is source 1<option value=2>Camera 1 is source 0</select></label>
<button id=rescan>Reconnect to the Osee</button></section>
<section><h2>Device</h2><dl id=info></dl>
<div class=row style="margin-top:1rem"><a class=btn href=/wifi>Change WiFi</a><button id=restart>Restart</button></div>
</section><section><h2>Add another light</h2><p class=mut style="margin:0 0 .8rem">Copies this light's WiFi to a new TallyStick. No typing.</p>
<button id=shr>Share WiFi</button><p id=shmsg role=status style="margin:.8rem 0 0" hidden></p>
<details style="margin-top:.8rem"><summary>Get WiFi from another light</summary><p class=mut>Start Share WiFi on the other light first. This one then restarts in setup mode.</p><button id=rcv>Get WiFi</button></details></section>
<section><h2>Updates</h2><p id=vmsg role=status style="margin:0 0 .8rem"></p>
<button id=chk>Check for updates</button><button id=inst class=go hidden></button>
<details style="margin-top:1rem"><summary>Install from a file</summary>
<p class=mut>Choose a firmware.bin file, then press the front button on the light to allow it. Tally stops while it installs.</p>
<input type=file id=fw accept=.bin aria-label="Firmware file"><button id=up style="margin-top:.6rem">Install file</button><p id=upmsg role=status></p></details></section>
<div id=msg role=status hidden></div></main><script>
var $=function(i){return document.getElementById(i)},T={live:'LIVE',preview:'PREVIEW',off:'Standby',unknown:'No signal'},
L={nowifi:'No WiFi',searching:'Looking for the Osee',connecting:'Osee not connected',up:''},S=null,fails=0,busy=false,mt;
function say(t){$('msg').textContent=t;$('msg').hidden=false;clearTimeout(mt);mt=setTimeout(function(){$('msg').hidden=true},2500)}
function post(u,d){return fetch(u,{method:'POST',headers:{'X-Tally':'1'},body:new URLSearchParams(d||{})}).then(function(r){return r.text().then(function(t){if(!r.ok)throw Error(t);return t})})}
function save(d){return post('/api/config',d).then(function(){say('Saved');return poll()}).catch(function(e){say(e.message||'Not saved');S&&fill(S)})}
function src(n){if(n<0)return'none';if(S.zero&&n<4)return'Camera '+(n+1);if(n>0&&n<9)return'Camera '+n;if(n>4000&&n<4005)return'Camera '+(n-3996);
return{0:'Black',1000:'Colour bars',2001:'Colour 1',2002:'Colour 2',3010:'Media 1',3020:'Media 2',5001:'MultiSource'}[n]||'Source '+n}
function el(t,x,c){var e=document.createElement(t);e.textContent=x;if(c)e.className=c;return e}
for(var i=1;i<9;i++)(function(i){var b=el('button',i);b.setAttribute('aria-label','Camera '+i);b.onclick=function(){save({cam:i})};$('pick').append(b)})(i);
function fill(s){['name','bright','ip','num','eco'].forEach(function(k){if(document.activeElement!=$(k))$(k).value=s[k]});['dim','led','flash','beep','flip','keys'].forEach(function(k){$(k).checked=s[k]});$('bz').hidden=!s.buzzer}
function show(s){var up=s.link=='up';$('hero').className=up?s.tally:'';$('title').textContent=s.name?s.name+' - TallyStick':'TallyStick';
$('hcam').textContent='Camera '+s.cam;$('htxt').textContent=up?T[s.tally]:L[s.link];$('hsub').textContent=s.low?'Battery low: '+s.battery+'%':up?'Connected to '+s.osee:'';
$('cams').replaceChildren.apply($('cams'),s.cams.map(function(t,i){var d=el('div','',t);d.append(el('b',i+1),el('small',up?(t=='live'?'Live':t=='preview'?'Preview':'-'):'?'));return d}));
$('src').textContent=up?'Program: '+src(s.pgm)+'. Preview: '+src(s.pvw)+'.':'';
[].forEach.call($('pick').children,function(b,i){b.setAttribute('aria-pressed',i+1==s.cam)});
var r=s.rssi,h=Math.floor(s.uptime/3600),m=Math.floor(s.uptime/60)%60,I=[['WiFi',s.ssid+' ('+(r>-60?'strong':r>-75?'OK':'weak')+', '+r+' dBm)'],['Battery',s.battery<0?'Unknown':s.battery+'%'+(s.usb?', plugged in':s.low?', LOW':'')+(s.saving?', saving power':'')],['Address',s.self],['Also at',s.host+'.local'],['Osee firmware',s.ver||'-'],['Model',s.model],['TallyStick',s.fw],['Running for',(h?h+' h ':'')+m+' min'],['Last restart',s.reset]];
$('info').replaceChildren.apply($('info'),[].concat.apply([],I.map(function(x){return[el('dt',x[0]),el('dd',x[1])]})))}
function upd(s){var h={waiting:'Turn on the new light, or hold its side button for 3 seconds. Keep it close.',confirm:'If both lights show the same code, press the front button on this one.',sent:'Sent. The new light is restarting.',failed:'Sharing could not start. Restart this light and try again.'}[s.share];
$('shmsg').hidden=!h;$('shmsg').textContent=h||'';$('shr').textContent=s.share=='waiting'||s.share=='confirm'?'Cancel sharing':'Share WiFi';var o=s.online,w=s.update=='wait',m={idle:'Version '+s.fw+'.',checking:'Checking GitHub...',current:'Version '+s.fw+' is the latest.',available:'Version '+s.latest+' is available. You have '+s.fw+'.',installing:'Installing '+s.latest+': '+s.percent+'%. Tally keeps working.',ready:'Installed. Restarting as soon as this camera is off air.',failed:s.uperr+'. Try again.'}[o];
$('vmsg').textContent=w&&o=='available'?'Press the front button on the light to allow it.':m;$('chk').hidden=o=='available'||o=='installing'||o=='ready';$('chk').disabled=o=='checking';$('inst').hidden=o!='available';$('inst').disabled=w;$('inst').textContent='Install version '+s.latest}
$('shr').onclick=function(){post(S&&(S.share=='waiting'||S.share=='confirm')?'/api/unshare':'/api/share').then(poll).catch(function(e){say(e.message)})};
$('rcv').onclick=function(){if(confirm('Restart this light in setup mode? Tally stops until it has joined.'))act('/api/setup','Restarting in setup mode')()};
$('chk').onclick=function(){post('/api/check').then(poll).catch(function(e){say(e.message)})};$('inst').onclick=function(){post('/api/arm',{from:'github'}).then(poll).catch(function(e){say(e.message)})};
function poll(){return fetch('/api/state',{cache:'no-store'}).then(function(r){return r.json()}).then(function(s){S=s;fails=0;show(s);upd(s);fill(s)})
.catch(function(){if(++fails>2){$('hero').className='';$('htxt').textContent='Light not reachable';$('hsub').textContent='Check its power and WiFi'}})}
(function loop(){(busy||document.hidden?Promise.resolve():poll()).then(function(){setTimeout(loop,1000)})})();
$('name').onchange=function(){save({name:this.value})};$('bright').onchange=function(){save({bright:this.value})};$('eco').onchange=function(){save({eco:this.value})};$('num').onchange=function(){save({num:this.value})};
$('ip').onchange=function(){save({ip:this.value})};['dim','led','flash','beep','flip','keys'].forEach(function(k){$(k).onchange=function(){var d={};d[k]=this.checked?1:0;save(d)}});
function act(u,t){return function(){post(u).then(function(){say(t)}).catch(function(e){say(e.message)})}}
$('ident').onclick=act('/api/identify','The light is flashing blue');$('tryb').onclick=act('/api/beep','Beep');$('rescan').onclick=act('/api/reconnect','Reconnecting');
$('restart').onclick=function(){if(confirm('Restart the light? Tally stops for a few seconds.'))act('/api/restart','Restarting')()};
$('up').onclick=function(){var f=$('fw').files[0],m=$('upmsg');if(!f){m.textContent='Choose a file first.';return}$('up').disabled=true;busy=true;
function end(t){m.textContent=t;$('up').disabled=false;busy=false}
post('/api/arm').then(function(){m.textContent='Now press the front button on the light.';var n=0;(function w(){fetch('/api/state').then(function(r){return r.json()}).then(function(s){
if(s.update=='ok'){m.textContent='Updating. Keep the light powered.';var d=new FormData();d.append('fw',f);fetch('/api/update',{method:'POST',headers:{'X-Tally':'1'},body:d}).then(function(r){return r.text().then(function(t){end(r.ok?'Updated. The light is restarting.':t)})}).catch(function(){end('The connection dropped. Check the light, then try again.')})}
else if(s.update=='wait'&&n++<40)setTimeout(w,800);else end('Not approved on the light. Try again.')}).catch(function(){end('Light not reachable.')})})()}).catch(function(e){end(e.message)})};
</script></html>)~";

static const char PHONE[] PROGMEM = R"~(<!doctype html><html lang=en><meta charset=utf-8><meta name=viewport content="width=device-width,initial-scale=1,viewport-fit=cover"><title>Phone tally</title><style>
html,body{height:100%;margin:0}body{font-family:system-ui,sans-serif;background:#1c2a63;color:#fff;display:flex;flex-direction:column;align-items:center;justify-content:center;text-align:center;user-select:none;-webkit-user-select:none}
body.live{background:#e0000b}body.preview{background:#0b8f3c}body.off{background:#000;color:#9aa3ad}
#n{font-size:42vmin;font-weight:700;line-height:1}#t{font-size:10vmin;font-weight:700}
nav{position:fixed;bottom:max(1rem,env(safe-area-inset-bottom));display:flex;gap:.6rem}button,a{font:600 1rem system-ui;color:#fff;background:rgba(0,0,0,.45);border:1px solid rgba(255,255,255,.5);border-radius:8px;padding:.7rem 1rem;text-decoration:none}
</style><div id=n></div><div id=t role=status>Loading</div><nav><button id=p aria-label="Previous camera">&minus;</button><button id=q aria-label="Next camera">+</button><button id=f>Full screen</button><a href=/>Settings</a></nav><script>
var $=function(i){return document.getElementById(i)},c=+new URLSearchParams(location.search).get('cam')||0,last=0;
function draw(k,t){document.body.className=k;$('n').textContent=c||'';$('t').textContent=t}
function step(d){c=(c+d+7)%8+1;history.replaceState(null,'','?cam='+c);draw('','...')}
$('p').onclick=function(){step(-1)};$('q').onclick=function(){step(1)};
$('f').onclick=function(){var e=document.documentElement;if(document.fullscreenElement)document.exitFullscreen();else if(e.requestFullscreen)e.requestFullscreen();else $('t').textContent='Not supported on this phone'};
(function loop(){var ac=new AbortController(),k=setTimeout(function(){ac.abort()},2000);fetch('/api/state',{cache:'no-store',signal:ac.signal}).then(function(r){return r.json()}).then(function(s){last=Date.now();
if(!(c>0&&c<9))c=s.cam;var x=s.link=='up'?s.cams[c-1]:'';draw(x=='unknown'?'':x,{live:'LIVE',preview:'PREVIEW',off:'STANDBY'}[x]||'NO SWITCHER')}).catch(function(){if(Date.now()-last>2500)draw('','NO CONNECTION')}).then(function(){clearTimeout(k);setTimeout(loop,400)})})();
</script></html>)~";

// Reads a WiFi QR code from a picture and fills in the join form. Nothing leaves the phone until Join.
static const char QR_PAGE_JS[] PROGMEM = R"~(
g('q').onclick=function(){g('f').click()};
function lib(){return window.jsQR?Promise.resolve():new Promise(function(y,n){var e=document.createElement('script');e.src='/qr.js';e.onload=y;e.onerror=function(){n(Error('Could not load the QR reader. Try again.'))};document.head.appendChild(e)})}
function pic(f){return new Promise(function(y,n){var i=new Image();i.onload=function(){y(i)};i.onerror=function(){n(Error('That file is not a picture this phone can open.'))};i.src=URL.createObjectURL(f)})}
function wifi(t){if(!/^WIFI:/i.test(t))return null;var o={},k='',v='',inv=false;t=t.slice(5);for(var i=0;i<t.length;i++){var c=t[i];if(c=='\\'&&i+1<t.length){c=t[++i];if(inv)v+=c;else k+=c}else if(!inv&&c==':')inv=true;else if(c==';'){if(k)o[k.toUpperCase()]=v;k=v='';inv=false}else if(inv)v+=c;else k+=c}if(k&&inv)o[k.toUpperCase()]=v;return o.S?o:null}
function read(i){var best=null;[900,500,1500].some(function(m){var r=Math.min(1,m/Math.max(i.width,i.height)),c=document.createElement('canvas');c.width=Math.round(i.width*r);c.height=Math.round(i.height*r);var x=c.getContext('2d');x.fillStyle='#fff';x.fillRect(0,0,c.width,c.height);x.drawImage(i,0,0,c.width,c.height);var d=x.getImageData(0,0,c.width,c.height),q=jsQR(d.data,c.width,c.height);if(q&&q.data)best=q.data;return best});return best}
g('f').onchange=function(){var f=this.files[0];if(!f)return;g('m').className='';g('m').textContent='Reading...';
lib().then(function(){return pic(f)}).then(function(i){var t=read(i);if(!t)throw Error('No QR code found. Try a clearer or closer picture.');var w=wifi(t);if(!w)throw Error('That QR code is not for WiFi.');
var n=[].filter.call(document.querySelectorAll('.n'),function(e){return e.dataset.s==w.S})[0],o=!w.P||/^nopass$/i.test(w.T||'');
g('s').value=w.S;g('t').textContent=w.S;g('w').hidden=o;g('p').required=!o;g('p').minLength=o?0:8;g('p').value=o?'':w.P;g('a').hidden=g('c').hidden=true;g('b').hidden=false;
g('m').textContent='';g('x').hidden=!!n}).catch(function(e){g('m').className='bad';g('m').textContent=e.message});this.value=''};
)~";

static const char ALL[] PROGMEM = R"~(<!doctype html><html lang=en><meta charset=utf-8><meta name=viewport content="width=device-width,initial-scale=1"><title>All lights - TallyStick</title><link rel=stylesheet href=/style.css><style>
main{max-width:64rem}
#top{display:flex;justify-content:space-between;align-items:baseline;gap:1rem}
#list{display:grid;grid-template-columns:repeat(auto-fill,minmax(17rem,1fr));gap:1rem}
article{background:var(--card);border:1px solid var(--line);border-radius:12px;overflow:hidden}
.st{display:flex;align-items:center;gap:.9rem;padding:.7rem 1rem;background:#1c2a63;color:#fff}
.st b{font-size:2.6rem;line-height:1.1;min-width:1.6rem;text-align:center}.st span{font-size:1.15rem;font-weight:600}
.st.live{background:#c4161c}.st.preview{background:#0b7a34}.st.off{background:#24282d}.st.gone{background:var(--off);color:var(--offt)}
.in{padding:.9rem 1rem 1rem}.in h2{margin:0;overflow-wrap:anywhere}.in p{margin:.2rem 0 .8rem}
.in label{display:block}.in label span{display:block;margin-bottom:.3rem}
#pre{display:flex;flex-wrap:wrap;gap:.5rem;margin:.8rem 0}#pre button{width:auto;flex:1 0 auto}#own{display:flex;gap:.5rem}#own input{flex:1;min-width:0}#own button{width:auto}
.warn{color:#b3261e;font-weight:600}@media(prefers-color-scheme:dark){.warn{color:#ff8a80}}
#msg{position:fixed;left:50%;bottom:1rem;transform:translateX(-50%);background:#15171a;color:#fff;border:1px solid #555;padding:.6rem 1rem;border-radius:8px}
</style><main><div id=top><h1>All lights</h1><a href=/>This light's settings</a></div>
<p id=note class=mut role=status>Looking for lights...</p><div id=list></div>
<section style="margin-top:1rem"><h2>Message to operators</h2>
<label><span>Send to</span><select id=to><option value="">All lights</option></select></label>
<div id=pre></div><form id=own><input id=txt maxlength=40 autocomplete=off aria-label="Your own message" placeholder="Your own message"><button class=go>Send</button></form>
<p class=mut>Fills the screen in standby. On LIVE and PREVIEW it only uses a strip at the bottom. The front button marks it as seen. Clears itself after 2 minutes.</p><button id=clr type=button>Clear messages</button></section>
<section style="margin-top:1rem"><h2>Updates</h2><p id=umsg role=status style="margin:0 0 .8rem"></p><button id=upd hidden></button></section>
<p class=mut>Lights on this WiFi appear here by themselves within a few seconds.</p>
<div id=msg role=status hidden></div></main><script>
var $=function(i){return document.getElementById(i)},C={},fails=0,mt;
function say(t){$('msg').textContent=t;$('msg').hidden=false;clearTimeout(mt);mt=setTimeout(function(){$('msg').hidden=true},3000)}
function el(t,x,c){var e=document.createElement(t);if(x!=null)e.textContent=x;if(c)e.className=c;return e}
function send(s,u,d){d=d||{};if(!s.self){d.host=s.host;u='/api/light'}return fetch(u,{method:'POST',headers:{'X-Tally':'1'},body:new URLSearchParams(d)}).then(function(r){return r.text().then(function(t){if(!r.ok)throw Error(t)})})
.catch(function(e){throw Error(e instanceof TypeError?'Could not reach the light that serves this page.':e.message)})}
function V(v){var a=(v||'0').split('.');return a[0]*1e6+a[1]*1e3+parseInt(a[2]||0)}
var asked=0,first=null,leaving=0;
function names(a){return a.map(label).join(', ')}
function updates(a){var me=a.filter(function(s){return s.self})[0],on=a.filter(function(s){return s.ago<=8}),best=me.latest||'';on.forEach(function(s){if(V(s.fw)>V(best))best=s.fw});
if(!first)first=me.fw;else if(first!=me.fw){location.reload();return}leaving=me.updating;
var old=on.filter(function(s){return V(s.fw)<V(best)||s.newer}),ins=on.filter(function(s){return s.updating}),Q=on.filter(function(s){return s.asking}),later=Q.filter(function(s){return s.tally=='live'||s.tally=='preview'}),ask=Q.filter(function(s){return later.indexOf(s)<0}),chk=on.filter(function(s){return s.checking}),bad=on.filter(function(s){return s.failed}),no=old.filter(function(s){return!s.can}),recent=Date.now()-asked<6e5,m=[],busy=Q.length+ins.length+chk.length||Date.now()-asked<4000;
if(ask.length)m.push('Press the front button on: '+names(ask)+'. The side button means not now.');if(later.length)m.push('Waiting for standby before asking: '+names(later)+'.');
if(ins.length)m.push('Installing on: '+names(ins)+'. Each light restarts once its camera is off air.');
if(!Q.length&&!ins.length&&chk.length)m.push('Checking GitHub...');
if(!busy){if(old.length)m.push((old.some(function(s){return V(s.fw)<V(best)})?'Version '+best:'A new version')+' is available for '+(old.length==1?label(old[0]):old.length+' lights')+'.');else m.push(me.latest?(on.length==1?'This light has':'All lights have')+' the latest version, '+best+'.':'Not checked yet.')}
if(bad.length&&recent&&!chk.length)m.push('Could not update or check: '+names(bad)+'. Try again.');
if(no.length)m.push('Too old to update from here: '+names(no)+'. Open Settings on '+(no.length==1?'it':'each one')+' and update there.');
$('umsg').textContent=m.join(' ');var n=old.length-no.length;$('upd').hidden=false;$('upd').disabled=!!busy;$('upd').className=n?'go':'';$('upd').textContent=n?(n==1?'Update 1 light':'Update all '+n+' lights'):'Check for updates';upd.n=n}
function upd(){asked=Date.now();$('upd').disabled=true;fetch('/api/updateall',{method:'POST',headers:{'X-Tally':'1'},body:new URLSearchParams(upd.n?{}:{check:1})}).then(function(r){if(!r.ok)throw 0}).catch(function(){asked=0;say('That did not work. Try again.')})}
function label(s){return s.name||s.host}
var M={};
function plain(t){return t.replace(/[\u2018\u2019\u02bc]/g,"'").replace(/[\u201c\u201d]/g,'"').replace(/[\u2013\u2014]/g,'-').replace(/\u2026/g,'...').normalize('NFD').replace(/[\u0300-\u036f]/g,'').replace(/\s+/g,' ').trim()}
function tell(t){t=plain(t);if(/[^ -~]/.test(t)){say('The lights can only show English letters, numbers and signs.');return Promise.resolve(false)}if(t.length>40){say('Up to 40 characters.');return Promise.resolve(false)}
var h=$('to').value,on=Object.keys(C).map(function(k){return C[k].s}).filter(function(s){return s.ago<=8&&(!h||s.host==h)}),d={text:t};if(h)d.host=h;
return fetch('/api/message',{method:'POST',headers:{'X-Tally':'1'},body:new URLSearchParams(d)}).then(function(r){return r.text().then(function(x){if(!r.ok)throw Error(x);
on.forEach(function(s){if(s.texts)M[s.host]=t?{id:+x,t:t,at:Date.now()}:null});var o=on.filter(function(s){return!s.texts});say((t?'Sent':'Cleared')+(o.length?'. Too old for messages, update first: '+names(o):''));poll();return true})})
.catch(function(e){say(e instanceof TypeError?'Could not reach the light that serves this page.':e.message);return false})}
function news(c,s){var m=M[s.host],t='',w=false,on=s.mid==(m&&m.id);if(m){if(on&&s.msg){m.got=1;if(s.msg==1)t='On screen: '+m.t;else{m.end=m.end||Date.now();t=s.msg==2?'Seen: '+m.t:'Not seen in 2 minutes: '+m.t;w=s.msg==3}}else if(m.got)M[s.host]=null;else if(Date.now()-m.at>4000){t='Not delivered: '+m.t;w=true;m.end=m.end||Date.now()}else t='Sending: '+m.t;if(m.end&&Date.now()-m.end>6e4)M[s.host]=null}
if(!t&&s.msg==1)t='A message is on screen.';c.m.textContent=t;c.m.hidden=!t;c.m.className=w?'warn':''}
function people(a){var k=a.map(function(s){return s.host+s.cam+label(s)}).join();if(k==people.k||document.activeElement==$('to'))return;people.k=k;var v=$('to').value;$('to').length=1;
a.forEach(function(s){var o=el('option','Camera '+s.cam+', '+label(s));o.value=s.host;$('to').append(o)});$('to').value=v;if($('to').selectedIndex<0)$('to').value=''}
function make(h){var c={a:el('article'),st:el('div',null,'st'),n:el('b'),t:el('span'),h:el('h2'),i:el('p',null,'mut'),w:el('p',null,'warn'),m:el('p'),sel:el('select'),f:el('button','Flash this light'),o:el('a','Settings','btn')};
for(var i=1;i<9;i++){var o=el('option','Camera '+i);o.value=i;c.sel.append(o)}
var inn=el('div',null,'in'),l=el('label'),r=el('div',null,'row');l.append(el('span','Camera'),c.sel);r.style.marginTop='.8rem';r.append(c.f,c.o);c.st.append(c.n,c.t);inn.append(c.h,c.i,c.w,c.m,l,r);c.a.append(c.st,inn);
c.sel.onchange=function(){var v=c.sel.value;c.want=v;c.hold=Date.now()+3000;send(c.s,'/api/config',{cam:v}).then(poll).catch(function(e){c.want=c.hold=0;say(e.message);poll()})};
c.f.onclick=function(){send(c.s,'/api/identify').then(function(){say(label(c.s)+' is flashing blue')}).catch(function(e){say(e.message)})};return C[h]=c}
function up(c,s){c.s=s;news(c,s);if(c.want){if(s.cam==c.want){say(label(s)+' is now camera '+s.cam);c.want=c.hold=0}else if(c.hold<Date.now()){say(label(s)+' did not answer. It is still camera '+s.cam+'.');c.want=0}}var gone=s.ago>8,ok=s.link=='up';
c.st.className='st '+(gone?'gone':ok?s.tally:'');c.n.textContent=s.cam;
c.t.textContent=gone?'Not responding':ok?{live:'LIVE',preview:'PREVIEW',off:'Standby',unknown:'Waiting'}[s.tally]:s.link=='nowifi'?'No WiFi':'No switcher';
c.h.textContent=label(s);c.i.textContent=(s.battery<0?'Battery unknown':'Battery '+s.battery+'%'+(s.usb?', plugged in':''))+'. WiFi '+(s.rssi>-60?'strong':s.rssi>-75?'OK':'weak')+'. '+s.ip+(s.self?'. You are on this one.':'');
var w=[];if(gone)w.push('Last heard '+(s.ago<120?s.ago+' seconds':Math.round(s.ago/60)+' minutes')+' ago. Check its power and WiFi.');else{if(s.low)w.push('Battery low. Plug it in.');if(!ok&&s.link!='nowifi')w.push('Not connected to the Osee.');if(s.updating)w.push(s.percent>=100?'Update installed. Restarts when off air.':'Installing an update: '+s.percent+'%.');if(s.asking)w.push(s.tally=='live'||s.tally=='preview'?'Will ask to update once in standby.':'Press its front button to update.')}
c.w.textContent=w.join(' ');c.w.hidden=!w.length;c.w.className=(s.updating||s.asking)&&w.length==1&&!gone?'':'warn';
if(document.activeElement!=c.sel&&!(c.hold>Date.now()))c.sel.value=s.cam;c.sel.disabled=gone;c.f.disabled=gone||s.tally=='live';c.o.href=s.self?'/':'http://'+s.ip+'/'}
function poll(){return fetch('/api/lights',{cache:'no-store'}).then(function(r){return r.json()}).then(function(a){fails=0;var seen={};
a.sort(function(x,y){return x.cam-y.cam||(x.host<y.host?-1:1)});a.forEach(function(s){seen[s.host]=1;up(C[s.host]||make(s.host),s)});
Object.keys(C).forEach(function(h){if(!seen[h]){C[h].a.remove();delete C[h]}});
var k=a.map(function(s){return s.host}).join();if(k!=poll.k&&!$('list').contains(document.activeElement)){poll.k=k;a.forEach(function(s){$('list').append(C[s.host].a)})}else a.forEach(function(s){if(!C[s.host].a.isConnected)$('list').append(C[s.host].a)});
var g=a.filter(function(s){return s.ago>8}).length,l=a.filter(function(s){return s.low&&s.ago<=8}).length;
$('note').textContent=a.length+(a.length==1?' light':' lights')+(g?', '+g+' not responding':'')+(l?', '+l+' with a low battery':'')+'.';people(a);updates(a)})
.catch(function(){if(++fails>2)$('note').textContent=leaving?'This light is restarting after its update. The page comes back by itself.':'Lost contact with the light that serves this page. Check your WiFi, or open this page from another light.'})}
$('upd').onclick=upd;
['Stand by','Go wide','Go tight','Hold shot','Check focus','Slow down'].forEach(function(t){var b=el('button',t);b.type='button';b.onclick=function(){tell(t)};$('pre').append(b)});
$('own').onsubmit=function(e){e.preventDefault();var v=$('txt').value;if(v.trim())tell(v).then(function(ok){if(ok)$('txt').value=''})};
$('clr').onclick=function(){tell('')};
(function loop(){(document.hidden?Promise.resolve():poll()).then(function(){setTimeout(loop,700)})})();
</script>)~";
