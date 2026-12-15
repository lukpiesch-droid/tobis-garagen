// End-to-End-Test der Firmware-Logik in der PC-Simulation (zwei Knoten)
global.TGC = require('../ui/crypto.js');
const TGClient = require('../ui/client.js');
const N1 = 'http://127.0.0.1:8081', N2 = 'http://127.0.0.1:8082';
let fails = 0, passes = 0;
const sleep = ms => new Promise(r => setTimeout(r, ms));
function ok(name, cond, extra) {
  if (cond) passes++; else fails++;
  console.log((cond ? '  ✓ ' : '  ✗ ') + name + (cond ? '' : '  → ' + JSON.stringify(extra)));
}
async function dbg(base, q) { return (await fetch(base + q)).json(); }
async function waitFor(fn, ms = 8000, step = 150) {
  const t0 = Date.now();
  while (Date.now() - t0 < ms) { const r = await fn(); if (r) return r; await sleep(step); }
  return null;
}

(async () => {
  console.log('Ersteinrichtung');
  const admin = new TGClient(N1);
  let h = await admin.getHello();
  ok('hello: Einrichtung nötig', h.setup === true && h.node === 1, h);
  let r = await admin.setup('Lukas', '246810', '1357', 'SuperGeheim1', 'Garage');
  ok('setup ok, Admin', r.ok === 1 && r.role === 2, r);
  r = await admin.setup('Fremder', '111111', '2222', 'abcdefgh1');
  ok('zweites setup abgelehnt', r.ok === 0 && r.status === 409, r);
  let st = await admin.call('/api/state');
  ok('state: 4 Tore für Admin', st.ok && st.g.length === 4 && st.me.role === 2, st);
  ok('Nr. 2 offline', st.nodes[1].on === false, st.nodes);

  console.log('Tor lokal');
  r = await admin.call('/api/gate', { g: 0 });
  ok('Haupttor ausgelöst', r.ok === 1 && r.st === 'ok' && r.s === 'oeffnet', r);
  let p = await dbg(N1, '/dbg/pulses');
  ok('Relais GPIO26 800 ms', p.length === 1 && p[0].pin === 26 && p[0].ms === 800, p);
  r = await admin.call('/api/gate', { g: 0 });
  ok('Doppelauslösung gesperrt', r.ok === 0 && r.err === 'busy', r);
  r = await admin.call('/api/gate', { g: 1 });
  ok('Nebentor ohne Nr. 2: nicht erreichbar', r.ok === 0 && r.err === 'offline', r);

  console.log('Kopplung');
  r = await admin.call('/api/adm/pair');
  ok('Kopplung gestartet', r.ok === 1, r);
  let link = await waitFor(async () => { const l = await admin.call('/api/adm/link'); return l.paired && l.on ? l : null; });
  ok('gekoppelt und verbunden', !!link, link);
  ok('Prüfcode vorhanden', link && /^\d{4}$/.test(link.code), link);
  const n2 = new TGClient(N2);
  h = await waitFor(async () => { const x = await n2.getHello(); return x.setup === false ? x : null; });
  ok('Nr. 2 hat Einstellungen übernommen', !!h, h);

  console.log('Tor über Funk');
  await sleep(1000);
  r = await admin.call('/api/gate', { g: 1 });
  ok('Werkzeuggarage: Befehl gesendet', r.ok === 1 && r.st === 'wait', r);
  st = await waitFor(async () => { const s = await admin.call('/api/state'); return s.cmd && s.cmd.st >= 2 ? s : null; });
  ok('Antwort von Nr. 2: ok', st && st.cmd.st === 2, st && st.cmd);
  p = await dbg(N1, '/dbg/pulses');
  ok('Nr. 2 Relais GPIO27', p.some(x => x.node === 2 && x.pin === 27), p);

  console.log('Gast');
  const gast = new TGClient(N2);
  r = await gast.login('Anna', '1357');
  ok('Gast-Anmeldung an Nr. 2', r.ok === 1 && r.role === 1, r);
  st = await gast.call('/api/state');
  ok('Gast sieht 3 Tore (ohne Manuela)', st.ok && st.g.length === 3 && !st.g.some(g => g.i === 3), st.g);
  ok('Gast sieht Admin-Bereich nicht', !st.adm, st.adm);
  r = await gast.call('/api/gate', { g: 3 });
  ok('Manuela für Gast verboten', r.ok === 0, r);
  r = await gast.call('/api/adm/devs');
  ok('Admin-Funktion für Gast verboten', r.status === 403, r);
  await sleep(1800);
  r = await gast.call('/api/gate', { g: 0 });
  ok('Gast öffnet Haupttor über Nr. 2 → Nr. 1', r.ok === 1 && r.st === 'wait', r);
  st = await waitFor(async () => { const s = await gast.call('/api/state'); return s.cmd && s.cmd.st >= 2 ? s : null; });
  ok('Antwort ok', st && st.cmd.st === 2, st && st.cmd);
  const wrong = new TGClient(N1);
  r = await wrong.login('Hacker', '0000');
  ok('falsche PIN abgelehnt', r.ok === 0 && r.err === 'pin', r);

  console.log('Rechte & Zeitfenster');
  let devs = await admin.call('/api/adm/devs');
  ok('Geräteliste: 2 Geräte', devs.ok && devs.devs.length === 2, devs);
  const anna = devs.devs.find(d => d.n === 'Anna');
  const now = new Date(), mn = now.getHours() * 60 + now.getMinutes();
  // Fenster, das jetzt NICHT gilt
  const from = (mn + 120) % 1440, to = (mn + 180) % 1440;
  r = await admin.call('/api/adm/dev-set', { id: anna.id, times: 1, w: [[127, from, to], [0, 0, 0]] });
  ok('Zeitfenster gesetzt', r.ok === 1, r);
  await sleep(1500);
  st = await gast.call('/api/state');
  const g0 = st.g.find(g => g.i === 0);
  ok('Gast außerhalb der Zeit gesperrt', g0 && g0.ok === false && /Zeiten/.test(g0.why), g0);
  r = await admin.call('/api/adm/dev-set', { id: anna.id, times: 1, w: [[127, (mn + 1439) % 1440, (mn + 30) % 1440], [0, 0, 0]] });
  await sleep(1500);
  st = await gast.call('/api/state');
  ok('Gast innerhalb der Zeit erlaubt', st.g.find(g => g.i === 0).ok === true, st.g);
  r = await admin.call('/api/adm/dev-set', { id: anna.id, blk: 1 });
  await sleep(1200);
  r = await gast.call('/api/gate', { g: 0 });
  ok('gesperrtes Gerät abgelehnt', r.ok === 0 && r.err === 'blocked', r);
  r = await admin.call('/api/adm/dev-set', { id: anna.id, blk: 0, times: 0 });
  const self = devs.devs.find(d => d.me);
  r = await admin.call('/api/adm/dev-del', { id: self.id });
  ok('letzter Admin nicht löschbar', r.ok === 0 && r.err === 'lastadmin', r);

  console.log('Auto-Zu');
  r = await admin.call('/api/adm/cfg-set', { gates: [{ i: 0, r: 3 }] });
  ok('Laufzeit Haupttor 3 s', r.ok === 1, r);
  r = await admin.call('/api/adm/dev-set', { id: self.id, ac: [10, -1, -1, -1] });
  await sleep(4500); // Haupttor-Zustand von vorhin abwarten, dann bis "zu" weiterschalten
  for (let i = 0; i < 4; i++) {
    st = await admin.call('/api/state');
    if (st.g.find(g => g.i === 0).s === 'zu') break;
    await admin.call('/api/gate', { g: 0 });
    await sleep(4800);
  }
  st = await admin.call('/api/state');
  ok('Haupttor gilt als zu', st.g.find(g => g.i === 0).s === 'zu', st.g[0]);
  const before = (await dbg(N1, '/dbg/pulses')).filter(x => x.pin === 26).length;
  r = await admin.call('/api/gate', { g: 0 });
  st = await admin.call('/api/state');
  const ac = st.g.find(g => g.i === 0).ac;
  ok('Auto-Zu läuft (≈10 s)', ac >= 8 && ac <= 11, st.g[0]);
  await sleep(11500);
  const after = (await dbg(N1, '/dbg/pulses')).filter(x => x.pin === 26).length;
  ok('Auto-Zu hat geschlossen', after === before + 2, { before, after });
  r = await admin.call('/api/gate', { g: 0 });
  await sleep(300);
  r = await admin.call('/api/gate', { g: 0, a: 'cancel' });
  st = await admin.call('/api/state');
  ok('Auto-Zu abgebrochen', r.ok === 1 && st.g.find(g => g.i === 0).ac === -1, st.g[0]);
  await sleep(4000);
  await admin.call('/api/gate', { g: 0 }); // wieder zu
  await sleep(4000);

  console.log('Einmal-Codes');
  r = await admin.sealed('/api/adm/code-new', null);
  ok('code-new ohne Parameter = Standard', r.ok === 1, r);
  r = await admin.call('/api/adm/code-new', { t: 1, g: 2, ac: 60, h: 24, k: 2, n: 'Paketbote' });
  ok('2 Tor-Codes Magazin (versiegelt)', r.ok === 1 && !!r.box && !r.codes, r);
  let cl = await admin.sealed('/api/adm/codes');
  ok('Codes lesbar nur entschlüsselt', cl.ok === 1 && cl.codes.length >= 3, cl);
  const gc = cl.codes.find(c => c.t === 1 && c.g === 2);
  const vis = new TGClient(N1);
  r = await vis.useCode(gc.c.slice(0, 3) + ' ' + gc.c.slice(3));
  ok('Besucher öffnet Magazin mit Code', r.ok === 1 && r.gate === 2 && r.ac === 60, r);
  await sleep(1500);
  p = await dbg(N1, '/dbg/pulses');
  ok('Nr. 2 Relais GPIO23', p.some(x => x.node === 2 && x.pin === 23), p);
  r = await vis.useCode(gc.c);
  ok('Code nur einmal gültig', r.ok === 0 && r.err === 'code', r);
  r = await admin.call('/api/adm/code-new', { t: 2, gs: 1, d: 2, h: 48, k: 1, n: 'Handwerker' });
  cl = await admin.sealed('/api/adm/codes');
  const gcode = cl.codes.find(c => c.t === 2 && c.n === 'Handwerker');
  r = await vis.useCode(gcode.c);
  ok('Gast-Code erkannt', r.ok === 1 && r.guest === true, r);
  r = await vis.login('Handwerker Max', null, gcode.c);
  ok('Anmeldung mit Gast-Code', r.ok === 1 && r.role === 1, r);
  st = await vis.call('/api/state');
  ok('nur Haupttor, befristet', st.g.length === 1 && st.g[0].i === 0 && st.me.vu > Date.now() / 1000 + 86400, st);
  r = await new TGClient(N1).login('Nochmal', null, gcode.c);
  ok('Gast-Code verbraucht', r.ok === 0, r);

  console.log('Abgleich & Neustart');
  r = await admin.call('/api/adm/cfg-set', { name: 'Garage Tobi' });
  h = await waitFor(async () => { const x = await n2.getHello(); return x.name === 'Garage Tobi' ? x : null; });
  ok('Name auf Nr. 2 übernommen', !!h, h);
  await dbg(N1, '/dbg/reboot?node=2');
  st = await waitFor(async () => { const s = await admin.call('/api/state'); return s.nodes[1].on ? s : null; }, 12000);
  ok('Nr. 2 nach Neustart wieder verbunden', !!st, st && st.nodes);
  r = await gast.call('/api/state');
  ok('Gast-Gerät nach Neustart weiter gültig', r.ok === 1, r);
  const lg = await admin.call('/api/adm/log', { n: 100 });
  ok('Protokoll enthält Ereignisse von Nr. 2', lg.ok && lg.items.some(i => i.nd === 2), lg.items && lg.items.slice(0, 3));
  ok('Protokoll enthält Code-Nutzung', lg.items.some(i => i.ty === 4), null);

  console.log('Getrennt ändern, danach zusammenführen');
  await dbg(N1, '/dbg/link?on=0');
  await sleep(8000);
  const off1 = new TGClient(N1), off2 = new TGClient(N2);
  r = await off1.login('Offline-Eins', '1357');
  ok('Anmeldung an Nr. 1 ohne Funk', r.ok === 1, r);
  r = await off2.login('Offline-Zwei', '1357');
  ok('Anmeldung an Nr. 2 ohne Funk', r.ok === 1, r);
  devs = await admin.call('/api/adm/devs');
  const annaNow = devs.devs.find(d => d.n === 'Anna');
  r = await admin.call('/api/adm/dev-set', { id: annaNow.id, n: 'Anna (geändert)' });
  await dbg(N1, '/dbg/link?on=1');
  const merged = await waitFor(async () => {
    const a1 = await admin.call('/api/adm/devs');
    const l = await admin.call('/api/adm/link');
    const names = a1.devs.map(d => d.n);
    return l.sync && names.includes('Offline-Eins') && names.includes('Offline-Zwei') && names.includes('Anna (geändert)') ? names : null;
  }, 15000);
  ok('beide Offline-Anmeldungen und Änderung zusammengeführt', !!merged, merged);
  st = await off2.call('/api/state');
  ok('Gerät von Nr. 2 bleibt angemeldet', st.ok === 1, st);
  r = await admin.call('/api/adm/dev-del', { id: (await admin.call('/api/adm/devs')).devs.find(d => d.n === 'Offline-Zwei').id });
  const gone = await waitFor(async () => { const s2 = await off2.call('/api/state'); return s2.err === 'unknown' ? s2 : null; }, 8000);
  ok('Löschen an Nr. 1 wirkt auch an Nr. 2', !!gone, gone);

  console.log('Uhr');
  st = await gast.call('/api/state');
  ok('Nr. 2 hat Uhrzeit von Nr. 1', st.t > 1700000000, st.t);

  console.log('Sicherheit');
  // Wiederholte Anfrage
  const c = admin.creds();
  const ctr = String(admin.nextCtr());
  const body = JSON.stringify({ g: 0 });
  const mac = TGC.hex(TGC.hmac(TGC.unhex(c.key), admin.hello.boot + '|' + c.id + '|' + ctr + '|/api/gate|' + body).subarray(0, 16));
  const hd = { 'X-Tg-Id': c.id, 'X-Tg-Ctr': ctr, 'X-Tg-Mac': mac, 'X-Tg-Boot': admin.hello.boot, 'Content-Type': 'application/json' };
  let a1 = await fetch(N1 + '/api/gate', { method: 'POST', headers: hd, body }).then(x => x.json());
  let a2 = await fetch(N1 + '/api/gate', { method: 'POST', headers: hd, body }).then(x => x.json());
  ok('Wiederholung (Replay) abgelehnt', a1.ok === 1 && a2.err === 'replay', { a1, a2 });
  const hd2 = Object.assign({}, hd, { 'X-Tg-Ctr': String(admin.nextCtr()) });
  let a3 = await fetch(N1 + '/api/gate', { method: 'POST', headers: hd2, body: JSON.stringify({ g: 1 }) }).then(x => x.json());
  ok('manipulierte Anfrage abgelehnt', a3.err === 'auth', a3);
  for (let i = 0; i < 5; i++) await new TGClient(N1).login('X', '9999');
  r = await new TGClient(N1).login('X', '246810');
  ok('nach 5 Fehlversuchen Wartezeit', r.ok === 0 && r.status === 429, r);

  console.log('PIN ändern');
  const v = admin.verifier('97531', 20000);
  r = await admin.sealed('/api/adm/pins', { gs: v.s, gv: v.v });
  ok('Gast-PIN geändert', r.ok === 1, r);
  console.log(`\n${passes} bestanden, ${fails} fehlgeschlagen`);
  process.exit(fails ? 1 : 0);
})().catch(e => { console.error(e); process.exit(2); });
