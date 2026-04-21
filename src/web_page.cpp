#include "web_page.h"

// ==================== WEB ARAYÜZÜ (HTML/CSS/JS) ====================
// PROGMEM'de saklanan tam web sayfası

const char htmlPage[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="tr">
<head>
    <meta charset="UTF-8">
    <meta name="viewport" content="width=device-width, initial-scale=1.0, user-scalable=no">
    <title>LoRa Mesh Chat</title>
    <style>
        * { box-sizing: border-box; margin: 0; padding: 0; }
        body {
            font-family: 'Segoe UI', Tahoma, Geneva, Verdana, sans-serif;
            background: #0b141a;
            display: flex;
            flex-direction: column;
            height: 100vh;
            color: #e9edef;
        }
        header {
            background: linear-gradient(135deg, #1f2c33, #2a3942);
            color: #e9edef;
            padding: 10px 16px;
            display: flex;
            align-items: center;
            gap: 10px;
            border-bottom: 1px solid #313d45;
        }
        .header-icon {
            width: 38px; height: 38px;
            background: linear-gradient(135deg, #00a884, #25d366);
            border-radius: 50%;
            display: flex; align-items: center; justify-content: center;
            font-size: 17px;
            flex-shrink: 0;
        }
        .header-info { flex: 1; }
        .header-info h1 { font-size: 0.95em; font-weight: 600; }
        .header-info small {
            font-size: 0.65em; color: #8696a0;
            display: flex; align-items: center; gap: 5px;
        }
        .status-dot {
            width: 7px; height: 7px; background: #00a884;
            border-radius: 50%; display: inline-block;
            animation: pulse 2s infinite;
        }
        .status-dot.sleep { background: #f59e0b; }
        @keyframes pulse { 0%, 100% { opacity: 1; } 50% { opacity: 0.4; } }
        @keyframes pulse-emg { 0%, 100% { box-shadow: 0 0 0 0 rgba(239,68,68,0.4); } 50% { box-shadow: 0 0 0 5px rgba(239,68,68,0); } }
        .header-btns { display: flex; gap: 6px; align-items: center; flex-shrink: 0; }
        .hdr-btn {
            width: 32px; height: 32px;
            background: rgba(255,255,255,0.08); border: none; border-radius: 50%;
            color: #8696a0; font-size: 14px; cursor: pointer;
            display: flex; align-items: center; justify-content: center;
            transition: all 0.2s;
        }
        .hdr-btn:hover { background: rgba(255,255,255,0.15); color: #e9edef; }
        .hdr-btn.active { background: rgba(0,168,132,0.3); color: #00a884; }
        .mode-toggle { display: flex; align-items: center; gap: 5px; flex-shrink: 0; }
        .mode-toggle .label { font-size: 0.6em; color: #8696a0; text-align: right; line-height: 1.2; }
        .toggle-switch { position: relative; width: 40px; height: 22px; cursor: pointer; }
        .toggle-switch input { opacity: 0; width: 0; height: 0; }
        .toggle-slider {
            position: absolute; inset: 0; background: #00a884;
            border-radius: 22px; transition: background 0.3s ease;
        }
        .toggle-slider::before {
            content: ''; position: absolute; width: 16px; height: 16px;
            left: 3px; bottom: 3px; background: white; border-radius: 50%;
            transition: transform 0.3s ease; box-shadow: 0 1px 3px rgba(0,0,0,0.3);
        }
        .toggle-switch input:checked + .toggle-slider { background: #f59e0b; }
        .toggle-switch input:checked + .toggle-slider::before { transform: translateX(18px); }
        .stats-panel {
            display: none; background: linear-gradient(135deg, #111b21, #1a2730);
            border-bottom: 1px solid #313d45; padding: 8px 16px;
            font-size: 0.7em; color: #8696a0; overflow: hidden;
            transition: max-height 0.3s ease;
        }
        .stats-panel.open { display: block; }
        .stats-grid { display: grid; grid-template-columns: repeat(auto-fill, minmax(130px, 1fr)); gap: 6px; }
        .stat-item {
            background: rgba(255,255,255,0.04); border-radius: 6px;
            padding: 6px 8px; display: flex; flex-direction: column;
        }
        .stat-label { font-size: 0.85em; color: #667781; margin-bottom: 2px; }
        .stat-value { font-size: 1.1em; font-weight: 600; color: #e9edef; }
        .stat-value.good { color: #00a884; }
        .stat-value.warn { color: #f59e0b; }
        .stat-value.bad { color: #ef4444; }
        .sleep-banner {
            text-align: center; background: linear-gradient(135deg, #92400e, #b45309);
            color: #fef3c7; padding: 5px 12px; font-size: 0.7em; display: none;
        }
        .sleep-banner.active { display: block; }
        #chat-box {
            flex: 1; overflow-y: auto; padding: 10px 16px;
            display: flex; flex-direction: column; gap: 4px; background: #0b141a;
            background-image: radial-gradient(circle at 20% 50%, rgba(0,168,132,0.03) 0%, transparent 50%),
                              radial-gradient(circle at 80% 20%, rgba(37,211,102,0.03) 0%, transparent 50%);
        }
        #chat-box::-webkit-scrollbar { width: 5px; }
        #chat-box::-webkit-scrollbar-thumb { background: #374045; border-radius: 10px; }
        .msg {
            padding: 6px 10px; border-radius: 8px; max-width: 85%;
            word-wrap: break-word; position: relative; font-size: 14px; line-height: 1.4;
        }
        .msg-header { display: flex; align-items: center; gap: 6px; margin-bottom: 2px; flex-wrap: wrap; }
        .msg .msg-user { font-size: 0.75em; font-weight: 600; }
        .node-badge {
            font-size: 0.6em; font-weight: 600; padding: 1px 5px; border-radius: 4px;
            background: rgba(255,255,255,0.1); color: #8696a0; letter-spacing: 0.5px;
        }
        .signal-bars { display: inline-flex; align-items: flex-end; gap: 1px; height: 10px; margin-left: 2px; }
        .signal-bars .bar { width: 3px; background: #374045; border-radius: 1px; }
        .signal-bars .bar.active { background: #00a884; }
        .signal-bars .bar.active.warn { background: #f59e0b; }
        .signal-bars .bar.active.bad { background: #ef4444; }
        .signal-bars .bar:nth-child(1) { height: 3px; }
        .signal-bars .bar:nth-child(2) { height: 5px; }
        .signal-bars .bar:nth-child(3) { height: 7px; }
        .signal-bars .bar:nth-child(4) { height: 9px; }
        .signal-bars .bar:nth-child(5) { height: 11px; }
        .msg-footer {
            display: flex; align-items: center; justify-content: flex-end;
            gap: 6px; margin-top: 3px; font-size: 0.6em; color: #667781; flex-wrap: wrap;
        }
        .msg-time { white-space: nowrap; }
        .msg-meta-tag { padding: 0px 4px; border-radius: 3px; background: rgba(255,255,255,0.05); white-space: nowrap; }
        .msg-status-icon { font-weight: 600; }
        .msg-status-icon.sending { color: #8696a0; }
        .msg-status-icon.delivered { color: #53bdeb; }
        .msg-status-icon.failed { color: #ef4444; }
        .msg.remote { background: #1f2c33; align-self: flex-start; border-top-left-radius: 0; }
        .msg.remote .msg-user { color: #53bdeb; }
        .msg.remote .node-badge { background: rgba(83,189,235,0.15); color: #53bdeb; }
        .msg.local { background: #005c4b; align-self: flex-end; border-top-right-radius: 0; }
        .msg.local .msg-user { color: #a3e4a1; }
        .msg.local .node-badge { background: rgba(163,228,161,0.15); color: #a3e4a1; }
        .input-area {
            background: #1f2c33; padding: 8px 12px;
            display: flex; gap: 8px; align-items: center; border-top: 1px solid #313d45;
        }
        #messageInput {
            flex: 1; padding: 10px 14px; border: none; border-radius: 8px;
            outline: none; font-size: 14px; background: #2a3942; color: #e9edef;
        }
        #messageInput::placeholder { color: #8696a0; }
        #messageInput:focus { background: #323f49; }
        .send-btn {
            width: 42px; height: 42px; background: #00a884; color: white;
            border: none; border-radius: 50%; cursor: pointer; font-size: 18px;
            display: flex; align-items: center; justify-content: center;
            transition: background 0.15s, transform 0.1s; flex-shrink: 0;
        }
        .send-btn:hover { background: #06cf9c; }
        .send-btn:active { transform: scale(0.92); }
        .system-msg {
            text-align: center; font-size: 0.68em; color: #8696a0;
            background: rgba(31,44,51,0.8); padding: 4px 12px;
            border-radius: 6px; align-self: center; margin: 6px 0;
        }
    </style>
</head>
<body onload="checkUser()">
    <header>
        <div class="header-icon">&#x1F4E1;</div>
        <div class="header-info">
            <h1>LoRa Mesh Chat</h1>
            <small><span class="status-dot" id="statusDot"></span> <span id="statusText">Bagli - Surekli Calisma</span></small>
        </div>
        <div class="header-btns">
            <a href="/emg" class="hdr-btn" title="Acil Durum" style="background:rgba(239,68,68,0.2);color:#ef4444;text-decoration:none;animation:pulse-emg 2s infinite">&#x1F6A8;</a>
            <button class="hdr-btn" id="statsBtn" onclick="toggleStats()" title="Sistem Istatistikleri">&#x1F4CA;</button>
        </div>
        <div class="mode-toggle">
            <div class="label" id="modeLabel">Surekli<br>Calisma</div>
            <label class="toggle-switch">
                <input type="checkbox" id="sleepToggle" onchange="toggleSleepMode()">
                <span class="toggle-slider"></span>
            </label>
        </div>
    </header>
    <div class="stats-panel" id="statsPanel">
        <div class="stats-grid">
            <div class="stat-item"><span class="stat-label">Uptime</span><span class="stat-value" id="sUptime">&mdash;</span></div>
            <div class="stat-item"><span class="stat-label">Bos RAM</span><span class="stat-value" id="sFreeRam">&mdash;</span></div>
            <div class="stat-item"><span class="stat-label">Gonderilen</span><span class="stat-value" id="sTx">0</span></div>
            <div class="stat-item"><span class="stat-label">Alinan</span><span class="stat-value" id="sRx">0</span></div>
            <div class="stat-item"><span class="stat-label">ACK Basari</span><span class="stat-value good" id="sAckOk">0</span></div>
            <div class="stat-item"><span class="stat-label">ACK Basarisiz</span><span class="stat-value bad" id="sAckFail">0</span></div>
            <div class="stat-item"><span class="stat-label">Tekrar Gon.</span><span class="stat-value warn" id="sRetry">0</span></div>
            <div class="stat-item"><span class="stat-label">Relay</span><span class="stat-value" id="sRelay">0</span></div>
            <div class="stat-item"><span class="stat-label">Basari Orani</span><span class="stat-value" id="sRate">&mdash;</span></div>
            <div class="stat-item"><span class="stat-label">Bagli Client</span><span class="stat-value" id="sClients">&mdash;</span></div>
            <div class="stat-item"><span class="stat-label">Cihaz ID</span><span class="stat-value" id="sDevId">&mdash;</span></div>
            <div class="stat-item"><span class="stat-label">Son Mesaj</span><span class="stat-value" id="sLastRx">&mdash;</span></div>
        </div>
    </div>
    <div class="sleep-banner" id="sleepBanner">Uyku Modu Aktif - Cihaz periyodik olarak uyuyacak (pil tasarrufu)</div>
    <div id="chat-box">
        <div class="system-msg">Mesajlar uctan uca LoRa ile iletilir. Internet gerekmez.</div>
    </div>
    <div class="input-area">
        <input type="text" id="messageInput" placeholder="Mesaj yazin..." onkeydown="if(event.key==='Enter')sendMessage()">
        <button class="send-btn" onclick="sendMessage()">&#x27A4;</button>
    </div>
    <script>
        let userName="";let lastHash="";let statsOpen=false;
        function setCookie(n,v){document.cookie=n+"="+v+";path=/;max-age=31536000";}
        function getCookie(n){let r=document.cookie.match('(^|;)\\s*'+n+'\\s*=\\s*([^;]+)');return r?r.pop():"";}
        function checkUser(){
            userName=getCookie("chat_user");
            if(!userName){userName=prompt("Kullanici adinizi girin:");
            if(userName&&userName.trim()){userName=userName.trim();setCookie("chat_user",userName);}
            else{checkUser();return;}}
            fetchSleepStatus();fetchMessages();
            setInterval(fetchMessages,1200);setInterval(fetchSleepStatus,5000);setInterval(fetchStats,2000);
        }
        function formatUptimeJS(ms){
            let s=Math.floor(ms/1000),m=Math.floor(s/60),h=Math.floor(m/60),d=Math.floor(h/24);
            if(d>0)return d+'g '+(h%24)+'s';if(h>0)return h+'s '+(m%60)+'dk';
            if(m>0)return m+'dk '+(s%60)+'sn';return s+'sn';
        }
        function makeSignalBars(rssi){
            let bars=1;if(rssi>=-40)bars=5;else if(rssi>=-60)bars=4;
            else if(rssi>=-75)bars=3;else if(rssi>=-90)bars=2;
            let cls=bars>=4?'active':bars>=3?'active warn':'active bad';
            let html='<span class="signal-bars" title="RSSI: '+rssi+' dBm">';
            for(let i=1;i<=5;i++){html+='<span class="bar '+(i<=bars?cls:'')+'">'+'</span>';}
            return html+'</span>';
        }
        function getStatusIcon(status,rtt,retries){
            let txt='';
            switch(status){
                case 0:txt='<span class="msg-status-icon sending">&#x23F3;</span>';break;
                case 1:txt='<span class="msg-status-icon delivered">&#x2713;&#x2713;</span>';
                    if(rtt>0)txt+=' <span class="msg-meta-tag">'+rtt+'ms</span>';break;
                case 2:txt='<span class="msg-status-icon failed">&#x2717;</span>';break;
                default:return '';
            }
            if(retries>1)txt+=' <span class="msg-meta-tag">&#x1F501;'+retries+'x</span>';
            return txt;
        }
        function msToTime(ms){
            let totalSec=Math.floor(ms/1000);
            let h=Math.floor(totalSec/3600)%24;let m=Math.floor(totalSec/60)%60;
            return String(h).padStart(2,'0')+':'+String(m).padStart(2,'0');
        }
        function fetchMessages(){
            fetch('/getMessages').then(r=>r.json()).then(data=>{
                const hash=JSON.stringify(data);if(hash===lastHash)return;lastHash=hash;
                const box=document.getElementById('chat-box');
                let html='<div class="system-msg">Mesajlar uctan uca LoRa ile iletilir. Internet gerekmez.</div>';
                data.forEach(m=>{
                    const cls=m.remote?"remote":"local";const nodeId=m.node||'?';
                    const msgId=nodeId+':'+(m.seq||0);
                    const time=msToTime(m.localTs||m.ts||0);
                    const sigHtml=m.remote&&m.rssi&&m.rssi!==0?makeSignalBars(m.rssi):'';
                    const statusHtml=!m.remote?getStatusIcon(m.status,m.rtt,m.retry):'';
                    const hopHtml=m.hops>0?'<span class="msg-meta-tag">&#x1F500;'+m.hops+' hop</span>':'';
                    const sizeHtml=m.pktSize?'<span class="msg-meta-tag">'+m.pktSize+'B</span>':'';
                    html+='<div class="msg '+cls+'">'
                        +'<div class="msg-header">'
                        +'<span class="msg-user">'+m.user+'</span>'
                        +'<span class="node-badge">Node '+nodeId+'</span>'+sigHtml+'</div>'
                        +'<div class="msg-body">'+m.text+'</div>'
                        +'<div class="msg-footer">'+hopHtml+sizeHtml
                        +'<span class="msg-meta-tag">#'+msgId+'</span>'
                        +'<span class="msg-time">'+time+'</span>'+statusHtml+'</div></div>';
                });
                box.innerHTML=html;box.scrollTop=box.scrollHeight;
            });
        }
        function sendMessage(){
            const input=document.getElementById('messageInput');
            const msg=input.value.trim();if(!msg)return;input.value="";
            fetch('/send?user='+encodeURIComponent(userName)+'&msg='+encodeURIComponent(msg))
                .then(()=>fetchMessages());
        }
        function toggleSleepMode(){
            const checked=document.getElementById('sleepToggle').checked;
            fetch('/setSleep?enabled='+(checked?'1':'0')).then(()=>updateSleepUI(checked));
        }
        function fetchSleepStatus(){
            fetch('/getSleep').then(r=>r.json()).then(data=>{
                const en=data.sleepMode===true||data.sleepMode===1;
                document.getElementById('sleepToggle').checked=en;updateSleepUI(en);
            }).catch(()=>{});
        }
        function updateSleepUI(en){
            const dot=document.getElementById('statusDot');
            const text=document.getElementById('statusText');
            const label=document.getElementById('modeLabel');
            const banner=document.getElementById('sleepBanner');
            if(en){dot.classList.add('sleep');text.textContent='Uyku Modu - Pil Tasarrufu';
                label.innerHTML='Uyku<br>Modu';banner.classList.add('active');
            }else{dot.classList.remove('sleep');text.textContent='Bagli - Surekli Calisma';
                label.innerHTML='Surekli<br>Calisma';banner.classList.remove('active');}
        }
        function toggleStats(){
            statsOpen=!statsOpen;
            document.getElementById('statsPanel').classList.toggle('open',statsOpen);
            document.getElementById('statsBtn').classList.toggle('active',statsOpen);
            if(statsOpen)fetchStats();
        }
        function fetchStats(){
            if(!statsOpen)return;
            fetch('/getStats').then(r=>r.json()).then(d=>{
                document.getElementById('sUptime').textContent=formatUptimeJS(d.uptime);
                document.getElementById('sFreeRam').textContent=(d.freeRam/1024).toFixed(1)+' KB';
                document.getElementById('sTx').textContent=d.tx;
                document.getElementById('sRx').textContent=d.rx;
                document.getElementById('sAckOk').textContent=d.ackOk;
                document.getElementById('sAckFail').textContent=d.ackFail;
                document.getElementById('sRetry').textContent=d.retry;
                document.getElementById('sRelay').textContent=d.relay;
                document.getElementById('sClients').textContent=d.clients;
                document.getElementById('sDevId').textContent=d.devId;
                let total=d.ackOk+d.ackFail;
                if(total>0){let rate=Math.round((d.ackOk/total)*100);
                    let el=document.getElementById('sRate');el.textContent=rate+'%';
                    el.className='stat-value '+(rate>=80?'good':rate>=50?'warn':'bad');
                }else{document.getElementById('sRate').textContent='\u2014';}
                if(d.lastRx>0){let ago=Math.floor((d.uptime-d.lastRx)/1000);
                    document.getElementById('sLastRx').textContent=ago+' sn once';
                }else{document.getElementById('sLastRx').textContent='Yok';}
            }).catch(()=>{});
        }
    </script>
</body>
</html>
)rawliteral";

// ==================== ACİL DURUM WEB SAYFASI ====================
// JSON-driven, Dark Mode, Touch-Friendly
// PROGMEM'de saklanan tam acil durum sayfası

const char emgHtmlPage[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="tr">
<head>
    <meta charset="UTF-8">
    <meta name="viewport" content="width=device-width, initial-scale=1.0, user-scalable=no">
    <title>Acil Durum - LoRa Mesh</title>
    <style>
        * { box-sizing: border-box; margin: 0; padding: 0; }
        body {
            font-family: 'Segoe UI', Tahoma, Geneva, Verdana, sans-serif;
            background: #0b0e11;
            color: #e9edef;
            min-height: 100vh;
            display: flex;
            flex-direction: column;
        }
        header {
            background: linear-gradient(135deg, #1a0a0a, #2d1111);
            padding: 12px 16px;
            display: flex;
            align-items: center;
            gap: 12px;
            border-bottom: 2px solid #ef4444;
        }
        .hdr-icon {
            width: 42px; height: 42px;
            background: linear-gradient(135deg, #dc2626, #ef4444);
            border-radius: 50%;
            display: flex; align-items: center; justify-content: center;
            font-size: 20px;
            animation: pulse-red 1.5s infinite;
            flex-shrink: 0;
        }
        @keyframes pulse-red {
            0%, 100% { box-shadow: 0 0 0 0 rgba(239,68,68,0.6); }
            50% { box-shadow: 0 0 0 10px rgba(239,68,68,0); }
        }
        .hdr-title { flex: 1; }
        .hdr-title h1 { font-size: 1.05em; font-weight: 700; color: #fca5a5; }
        .hdr-title small { font-size: 0.65em; color: #8696a0; }
        .back-btn {
            padding: 8px 14px;
            background: rgba(255,255,255,0.08);
            border: 1px solid rgba(255,255,255,0.15);
            border-radius: 8px;
            color: #8696a0;
            font-size: 0.8em;
            cursor: pointer;
            text-decoration: none;
            transition: all 0.2s;
            white-space: nowrap;
            flex-shrink: 0;
        }
        .back-btn:hover { background: rgba(255,255,255,0.15); color: #e9edef; }
        .content { flex: 1; overflow-y: auto; padding: 12px 16px; }
        .category {
            margin-bottom: 16px;
        }
        .cat-header {
            display: flex;
            align-items: center;
            gap: 8px;
            padding: 8px 0 6px;
            border-bottom: 1px solid rgba(255,255,255,0.08);
            margin-bottom: 8px;
        }
        .cat-icon {
            width: 28px; height: 28px;
            border-radius: 6px;
            display: flex; align-items: center; justify-content: center;
            font-size: 14px;
            flex-shrink: 0;
        }
        .cat-name {
            font-size: 0.75em;
            font-weight: 700;
            letter-spacing: 1.5px;
            text-transform: uppercase;
        }
        .btn-grid {
            display: grid;
            grid-template-columns: 1fr 1fr;
            gap: 8px;
        }
        .emg-btn {
            display: flex;
            align-items: center;
            gap: 10px;
            min-height: 56px;
            padding: 10px 14px;
            border: 1px solid rgba(255,255,255,0.1);
            border-radius: 12px;
            background: rgba(255,255,255,0.04);
            color: #e9edef;
            font-size: 14px;
            font-weight: 500;
            cursor: pointer;
            transition: all 0.15s;
            -webkit-tap-highlight-color: transparent;
            user-select: none;
        }
        .emg-btn:hover { background: rgba(255,255,255,0.08); transform: translateY(-1px); }
        .emg-btn:active {
            transform: scale(0.97);
            background: rgba(255,255,255,0.12);
        }
        .emg-btn .btn-icon {
            font-size: 22px;
            flex-shrink: 0;
            width: 30px;
            text-align: center;
        }
        .emg-btn .btn-label {
            flex: 1;
            line-height: 1.3;
        }
        /* Toast */
        .toast {
            position: fixed;
            bottom: 24px;
            left: 50%;
            transform: translateX(-50%) translateY(100px);
            background: linear-gradient(135deg, #065f46, #047857);
            color: #d1fae5;
            padding: 12px 24px;
            border-radius: 12px;
            font-size: 14px;
            font-weight: 600;
            box-shadow: 0 8px 24px rgba(0,0,0,0.5);
            z-index: 1000;
            opacity: 0;
            transition: all 0.3s ease;
            pointer-events: none;
            text-align: center;
            max-width: 90%;
        }
        .toast.show {
            opacity: 1;
            transform: translateX(-50%) translateY(0);
        }
        .toast.error {
            background: linear-gradient(135deg, #7f1d1d, #991b1b);
            color: #fecaca;
        }
        /* Disabled state */
        .emg-btn.sending {
            opacity: 0.5;
            pointer-events: none;
        }
    </style>
</head>
<body>
    <header>
        <div class="hdr-icon">&#x1F6A8;</div>
        <div class="hdr-title">
            <h1>Acil Durum Mesaji</h1>
            <small>Tek tusla hizli bildirim gonderin</small>
        </div>
        <a href="/" class="back-btn">&#x2190; Chat</a>
    </header>
    <div class="content" id="emgContent"></div>
    <div class="toast" id="toast"></div>

    <script>
        const EMG_CONFIG = [
            { cat: "SAGLIK", icon: "\uD83C\uDFE5", color: "#ef4444", items: [
                { id: 1, label: "Doktor Lazim", icon: "\uD83E\uDE7A" },
                { id: 2, label: "Ilk Yardim Gerekli", icon: "\uD83E\uDE79" },
                { id: 3, label: "Ambulans Cagin", icon: "\uD83D\uDE91" },
                { id: 4, label: "Yarali Var", icon: "\uD83E\uDD15" }
            ]},
            { cat: "KONUM", icon: "\uD83D\uDCCD", color: "#3b82f6", items: [
                { id: 5, label: "Enkaz Altindayim", icon: "\uD83C\uDFDA\uFE0F" },
                { id: 6, label: "Konumumu Paylasiyorum", icon: "\uD83D\uDCE1" },
                { id: 7, label: "Guvendeyim", icon: "\u2705" },
                { id: 8, label: "Buraya Gelin", icon: "\uD83D\uDC49" }
            ]},
            { cat: "YARDIM", icon: "\uD83C\uDD98", color: "#f59e0b", items: [
                { id: 9,  label: "Yiyecek/Su Lazim", icon: "\uD83C\uDF4E" },
                { id: 10, label: "Barinma Lazim", icon: "\uD83C\uDFE0" },
                { id: 11, label: "Yangin Var", icon: "\uD83D\uDD25" },
                { id: 12, label: "Yol Kapali", icon: "\uD83D\uDEA7" },
                { id: 13, label: "Elektrik Yok", icon: "\u26A1" },
                { id: 14, label: "Cocuk/Yasli Kayip", icon: "\uD83D\uDC64" },
                { id: 15, label: "Tehlike - Uzak Durun", icon: "\u2622\uFE0F" }
            ]}
        ];

        function renderUI() {
            const container = document.getElementById('emgContent');
            let html = '';
            EMG_CONFIG.forEach(cat => {
                html += '<div class="category">';
                html += '<div class="cat-header">';
                html += '<div class="cat-icon" style="background:' + cat.color + '22;border:1px solid ' + cat.color + '44">' + cat.icon + '</div>';
                html += '<span class="cat-name" style="color:' + cat.color + '">' + cat.cat + '</span>';
                html += '</div>';
                html += '<div class="btn-grid">';
                cat.items.forEach(item => {
                    html += '<button class="emg-btn" id="emg-' + item.id + '" style="border-color:' + cat.color + '33" onclick="sendEmg(' + item.id + ',this)">';
                    html += '<span class="btn-icon">' + item.icon + '</span>';
                    html += '<span class="btn-label">' + item.label + '</span>';
                    html += '</button>';
                });
                html += '</div></div>';
            });
            container.innerHTML = html;
        }

        function showToast(msg, isError) {
            const t = document.getElementById('toast');
            t.textContent = msg;
            t.className = 'toast show' + (isError ? ' error' : '');
            setTimeout(() => { t.className = 'toast'; }, 2500);
        }

        function sendEmg(code, btnEl) {
            btnEl.classList.add('sending');
            fetch('/api/emg?c=' + code, { method: 'POST' })
                .then(r => {
                    if (r.ok) {
                        showToast('\u2705 Acil mesaj gonderildi! (Kod: ' + code + ')', false);
                    } else {
                        showToast('\u274C Gonderim basarisiz!', true);
                    }
                })
                .catch(() => {
                    showToast('\u274C Baglanti hatasi!', true);
                })
                .finally(() => {
                    setTimeout(() => btnEl.classList.remove('sending'), 1000);
                });
        }

        renderUI();
    </script>
</body>
</html>
)rawliteral";
