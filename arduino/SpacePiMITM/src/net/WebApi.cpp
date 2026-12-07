#include "WebApi.h"

#include <ESPmDNS.h>
#include <WebServer.h>
#include <WiFi.h>

#include "../../config.h"
#include "../Control.h"
#include "../proto/Hex.h"
#include "../rfid/Rfid.h"
#include "../sensors/Probes.h"

#if __has_include("../../secrets.h")
#include "../../secrets.h"
#endif
#ifndef WIFI_SSID
#define WIFI_SSID ""
#define WIFI_PASSWORD ""
#endif

using namespace spx;

namespace webapi {

static WebServer server(80);
static bool apMode = false;

static const char kPage[] PROGMEM = R"HTML(<!doctype html>
<html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>SpacePi MITM</title>
<style>
body{font:14px/1.4 system-ui,sans-serif;margin:16px;background:#111;color:#ddd}
h1{font-size:18px}button{margin-right:6px}
pre{background:#000;padding:8px;height:50vh;overflow:auto;font:12px ui-monospace,monospace}
table{border-collapse:collapse}td,th{padding:2px 8px;border-bottom:1px solid #333;font:12px ui-monospace,monospace}
.D{color:#7cf}.M{color:#fc7}.BAD{color:#f66}.INJ,.MOD{color:#6f6}
</style></head><body>
<h1>SpacePi X4 MITM</h1>
<div id="st">...</div>
<div id="rf"></div>
<p><button onclick="post('/api/mode?m=pass')">Passthrough</button>
<button onclick="post('/api/mode?m=intercept')">Intercept</button>
<button onclick="post('/api/baud?b=auto')">Autobaud</button>
<button onclick="paused=!paused;this.textContent=paused?'Resume':'Pause'">Pause</button></p>
<p>Inject <select id="to"><option value="mcu">to MCU</option><option value="display">to display</option></select>
<input id="hex" placeholder="cmd payload, e.g. 06 00 01" size="28"><button onclick="inj()">Send</button></p>
<pre id="log"></pre>
<h2 style="font-size:15px">Commands seen</h2><table id="cen"></table>
<script>
let since=0,paused=false;const log=document.getElementById('log');
const esc=t=>String(t).replace(/[&<>"]/g,c=>'&#'+c.charCodeAt(0)+';');
function post(u){fetch(u,{method:'POST'}).then(r=>r.text()).then(t=>console.log(t))}
function inj(){post('/api/inject?to='+to.value+'&hex='+encodeURIComponent(hex.value))}
async function tick(){
 try{
  const s=await (await fetch('/api/status')).json();
  const pr=s.probes.c.map((c,i)=>`P${i+1} ${c===null?'--':c+'°C'}`).join('  ')+(s.probes.supply_v===null?'':`  3V3 ${s.probes.supply_v} V${s.probes.supply_measured?'':' (assumed)'}`);
  st.textContent=`probes: ${s.probes.ok?pr:'ADS1115 not found'} | baud ${s.baud}${s.autobaud?' (detecting)':''} | mode ${s.mode} | D>M ${s.d2m.good} ok / ${s.d2m.bad} bad / ${s.d2m.raw} raw | M>D ${s.m2d.good} ok / ${s.m2d.bad} bad / ${s.m2d.raw} raw`;
  rf.innerHTML=s.rfid.map((r,i)=>`S${i+1}: `+(r.reader!=='ok'?'reader '+r.reader:r.present?`<span style="color:${r.color||'#ddd'}">&#9632;</span> ${esc(r.material)} ${esc(r.variant)}${r.dry_c>0?` (dry ${r.dry_c}°C ${r.dry_h}h)`:''}`:'empty')+(r.conflict?' <b style="color:#f66">conflict</b>':'')).join(' &nbsp;|&nbsp; ');
  if(!paused){
   const f=await (await fetch('/api/frames?since='+since)).json();since=f.next;
   for(const e of f.entries){const l=document.createElement('div');l.className=e.dir[0]+' '+e.kind;
    l.textContent=`${(e.ms/1000).toFixed(3).padStart(10)} ${e.dir} ${e.kind} ${e.hex}${e.trunc?' ...':''}`;log.appendChild(l)}
   while(log.childNodes.length>500)log.removeChild(log.firstChild);log.scrollTop=log.scrollHeight;
  }
  const c=await (await fetch('/api/census')).json();
  cen.innerHTML='<tr><th>dir</th><th>cmd</th><th>count</th><th>last payload</th></tr>'+c.map(r=>`<tr><td>${r.dir}</td><td>${r.cmd}</td><td>${r.count}</td><td>${r.last}</td></tr>`).join('');
 }catch(e){}
 setTimeout(tick,500);
}
tick();
</script></body></html>)HTML";

static const char* kindName(TapKind k) { return tapTag(k); }

static String probesJson() {
  String j = "{\"ok\":" + String(probes::ok() ? "true" : "false") + ",\"supply_v\":" + (isnan(probes::supplyVolts()) ? String("null") : String(probes::supplyVolts(), 4)) +
             ",\"supply_measured\":" + (probes::supplyMeasured() ? "true" : "false") + ",\"c\":[";
  for (int i = 0; i < probes::count(); ++i) {
    probes::Reading r = probes::get(i);
    if (i) j += ',';
    j += r.present ? String(r.celsius, 1) : String("null");
  }
  return j + "]}";
}

static String jsonStr(const char* v) {
  String o = "\"";
  for (; *v; ++v) {
    if ((uint8_t)*v < 32) continue;
    if (*v == '"' || *v == '\\') o += '\\';
    o += *v;
  }
  return o + "\"";
}

static String rfidJson() {
  String j = "[";
  for (int i = 0; i < rfid::slots(); ++i) {
    rfid::Slot s = rfid::get(i);
    if (i) j += ',';
    j += String("{\"reader\":\"") +
         (s.reader == rfid::ReaderState::Ok ? "ok" : s.reader == rfid::ReaderState::Missing ? "missing" : "off") +
         "\",\"present\":" + (s.present ? "true" : "false") + ",\"conflict\":" + (s.conflict ? "true" : "false") +
         ",\"tags_seen\":" + String(s.tagsSeen);
    if (s.present) {
      char uid[31], color[8];
      toHex(s.info.uid, s.info.uidLen, uid, sizeof uid);
      snprintf(color, sizeof color, "#%02X%02X%02X", s.info.rgb[0], s.info.rgb[1], s.info.rgb[2]);
      j += String(",\"format\":\"") + formatName(s.info.format) + "\",\"uid\":\"" + uid +
           "\",\"material\":" + jsonStr(s.info.material) + ",\"variant\":" + jsonStr(s.info.variant) +
           ",\"color\":" + (s.info.hasColor ? String("\"") + color + "\"" : String("null")) +
           ",\"weight_g\":" + String(s.info.weightG) + ",\"dry_c\":" + String(s.info.dryTempC) +
           ",\"dry_h\":" + String(s.info.dryHours) + ",\"dry_from_tag\":" + (s.info.dryFromTag ? "true" : "false") +
           ",\"nozzle_min_c\":" + String(s.info.nozzleMinC) + ",\"nozzle_max_c\":" + String(s.info.nozzleMaxC) +
           ",\"since_ms\":" + String(s.sinceMs);
    }
    j += '}';
  }
  return j + "]";
}

static void sendStatus() {
  auto stats = [](Dir d) {
    const FrameParser& p = control::parser(d);
    return String("{\"good\":") + p.goodFrames() + ",\"bad\":" + p.badFrames() + ",\"raw\":" + p.rawBytes() + "}";
  };
  String j = "{\"baud\":" + String(control::baud()) + ",\"autobaud\":" + (control::autobaudBusy() ? "true" : "false") +
             ",\"mode\":\"" + (control::mode() == Mode::Passthrough ? "passthrough" : "intercept") +
             "\",\"d2m\":" + stats(Dir::DisplayToMcu) + ",\"m2d\":" + stats(Dir::McuToDisplay) +
             ",\"uptime_ms\":" + String(millis()) + ",\"probes\":" + probesJson() + ",\"rfid\":" + rfidJson() + "}";
  server.send(200, "application/json", j);
}

static void sendFrames() {
  uint32_t since = server.hasArg("since") ? (uint32_t)strtoul(server.arg("since").c_str(), nullptr, 10) : 0;
  static LogEntry batch[64];
  size_t n = control::traffic().readSince(since, batch, 64);
  String j;
  j.reserve(n * 200 + 40);
  j = "{\"next\":" + String(since) + ",\"entries\":[";
  char hex[LogEntry::kMaxBytes * 3 + 1];
  for (size_t i = 0; i < n; ++i) {
    const LogEntry& e = batch[i];
    toHex(e.bytes, e.stored(), hex, sizeof hex);
    if (i) j += ',';
    j += "{\"seq\":" + String(e.seq) + ",\"ms\":" + String(e.ms) + ",\"dir\":\"" + dirTag(e.dir) + "\",\"kind\":\"" +
         kindName(e.kind) + "\",\"size\":" + String(e.size) + ",\"trunc\":" + (e.size > e.stored() ? "true" : "false") +
         ",\"hex\":\"" + hex + "\"}";
  }
  j += "]}";
  server.send(200, "application/json", j);
}

static void sendCensus() {
  static CensusRow rows[128];
  size_t n = control::commands().snapshot(rows, 128);
  String j = "[";
  char hex[CensusRow::kMaxPayload * 3 + 1];
  char cmd[5];
  for (size_t i = 0; i < n; ++i) {
    size_t len = rows[i].lastLen < CensusRow::kMaxPayload ? rows[i].lastLen : CensusRow::kMaxPayload;
    toHex(rows[i].last, len, hex, sizeof hex);
    snprintf(cmd, sizeof cmd, "%02X", rows[i].cmd);
    if (i) j += ',';
    j += "{\"dir\":\"" + String(dirTag(rows[i].dir)) + "\",\"cmd\":\"" + cmd + "\",\"count\":" + String(rows[i].count) +
         ",\"last_ms\":" + String(rows[i].lastMs) + ",\"last\":\"" + hex + "\"}";
  }
  j += "]";
  server.send(200, "application/json", j);
}

static void postMode() {
  String m = server.arg("m");
  if (m == "pass" || m == "passthrough") {
    control::setMode(Mode::Passthrough);
  } else if (m == "intercept") {
    control::setMode(Mode::Intercept);
  } else {
    server.send(400, "text/plain", "m=pass|intercept");
    return;
  }
  server.send(200, "text/plain", "ok");
}

static void postBaud() {
  String b = server.arg("b");
  if (b == "auto") {
    control::autobaud();
  } else if (b.toInt() > 0) {
    control::setBaud((uint32_t)b.toInt());
  } else {
    server.send(400, "text/plain", "b=<baud>|auto");
    return;
  }
  server.send(200, "text/plain", "ok");
}

static void postInject() {
  String to = server.arg("to");
  uint8_t bytes[64];
  int n = parseHex(server.arg("hex").c_str(), bytes, sizeof bytes);
  if (n < 1 || (to != "mcu" && to != "display")) {
    server.send(400, "text/plain", "to=mcu|display&hex=<cmd> <payload...>");
    return;
  }
  Dir d = to == "mcu" ? Dir::DisplayToMcu : Dir::McuToDisplay;
  bool ok = control::inject(d, bytes[0], bytes + 1, (size_t)n - 1);
  server.send(ok ? 200 : 503, "text/plain", ok ? "queued" : "queue full");
}

void begin() {
  WiFi.setHostname(WIFI_HOSTNAME);
  if (strlen(WIFI_SSID)) {
    WiFi.mode(WIFI_STA);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    uint32_t t0 = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - t0 < 15000) delay(100);
  }
  if (WiFi.status() != WL_CONNECTED) {
    apMode = true;
    WiFi.mode(WIFI_AP);
    WiFi.softAP(AP_SSID, AP_PASSWORD);
  }
  MDNS.begin(WIFI_HOSTNAME);

  server.on("/", HTTP_GET, [] { server.send_P(200, "text/html", kPage); });
  server.on("/api/status", HTTP_GET, sendStatus);
  server.on("/api/frames", HTTP_GET, sendFrames);
  server.on("/api/census", HTTP_GET, sendCensus);
  server.on("/api/mode", HTTP_POST, postMode);
  server.on("/api/baud", HTTP_POST, postBaud);
  server.on("/api/inject", HTTP_POST, postInject);
  server.begin();
  MDNS.addService("http", "tcp", 80);
}

void loop() { server.handleClient(); }

void printStatus(Print& out) {
  if (apMode) {
    out.printf("wifi: AP \"%s\" at http://%s/\n", AP_SSID, WiFi.softAPIP().toString().c_str());
  } else {
    out.printf("wifi: http://%s/ or http://%s.local/\n", WiFi.localIP().toString().c_str(), WIFI_HOSTNAME);
  }
}

}  // namespace webapi
