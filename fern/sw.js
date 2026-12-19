// Garage Tobi · Fernzugriff: Seite zwischenspeichern, damit sie auch ohne Internet öffnet
const C = "tg-fern-1";
const FILES = ["./", "index.html", "manifest.json", "icon-v2-192.png", "https://cdn.jsdelivr.net/npm/mqtt@5/dist/mqtt.min.js"];
self.addEventListener("install", e => { self.skipWaiting(); e.waitUntil(caches.open(C).then(c => Promise.all(FILES.map(f => c.add(new Request(f, { mode: f.startsWith("http") ? "no-cors" : "same-origin" })).catch(() => {}))))); });
self.addEventListener("activate", e => e.waitUntil(self.clients.claim()));
self.addEventListener("fetch", e => {
  const r = e.request;
  if (r.method !== "GET") return;
  const u = new URL(r.url);
  if (u.origin !== location.origin && !u.href.startsWith("https://cdn.jsdelivr.net/npm/mqtt@5/")) return;
  // Immer zuerst aus dem Netz (neueste Version), ohne Netz aus dem Speicher
  e.respondWith(fetch(r).then(res => {
    if (res && (res.ok || res.type === "opaque")) { const cp = res.clone(); caches.open(C).then(c => c.put(r.mode === "navigate" ? "index.html" : r, cp)); }
    return res;
  }).catch(() => caches.match(r.mode === "navigate" ? "index.html" : r, { ignoreSearch: true }).then(m => m || caches.match(r))));
});
