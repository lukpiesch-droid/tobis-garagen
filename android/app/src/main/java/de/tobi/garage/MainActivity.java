package de.tobi.garage;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ActivityNotFoundException;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.net.ConnectivityManager;
import android.net.Network;
import android.net.NetworkCapabilities;
import android.net.NetworkRequest;
import android.net.MacAddress;
import android.net.Uri;
import android.net.wifi.WifiNetworkSpecifier;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.text.InputType;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.webkit.JavascriptInterface;
import android.webkit.ValueCallback;
import android.webkit.WebChromeClient;
import android.webkit.WebResourceError;
import android.webkit.WebResourceRequest;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.Button;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.TextView;

/**
 * Garage Tobi – Android-App.
 *
 * Verbindet sich nur für diese App mit dem WLAN "Tobias" (WifiNetworkSpecifier) und bindet
 * die App an dieses WLAN. Das Handy selbst bleibt mit 5G/Heim-WLAN im Internet.
 * Die Oberfläche ist dieselbe wie im Browser (vom ESP32 geladen).
 */
public class MainActivity extends Activity {
    private static final int BG = 0xFF050A14;
    private static final int REQ_FILE = 7;
    static final String APK_URL = "https://lukpiesch-droid.github.io/tobis-garagen/app/GarageTobi.apk";
    static final String VER_URL = "https://lukpiesch-droid.github.io/tobis-garagen/app/version.json";

    private WebView web;
    private LinearLayout overlay;
    private TextView status;
    private ConnectivityManager cm;
    private ConnectivityManager.NetworkCallback cb;
    private Network net;
    private SharedPreferences prefs;
    private final Handler ui = new Handler(Looper.getMainLooper());
    private boolean loaded = false;
    private ValueCallback<Uri[]> fileCb;
    private Button remoteBtn;
    private boolean remoteMode = false;

    @Override
    protected void onCreate(Bundle b) {
        super.onCreate(b);
        prefs = getSharedPreferences("garage", MODE_PRIVATE);
        cm = (ConnectivityManager) getSystemService(Context.CONNECTIVITY_SERVICE);

        FrameLayout root = new FrameLayout(this);
        root.setBackgroundColor(BG);

        web = new WebView(this);
        web.setBackgroundColor(BG);
        WebSettings s = web.getSettings();
        s.setJavaScriptEnabled(true);
        s.setDomStorageEnabled(true);
        s.setDatabaseEnabled(true);
        s.setCacheMode(WebSettings.LOAD_DEFAULT);
        s.setMediaPlaybackRequiresUserGesture(false);
        web.setWebViewClient(new WebViewClient() {
            @Override
            public boolean shouldOverrideUrlLoading(WebView v, WebResourceRequest r) {
                Uri u = r.getUrl();
                String h = u.getHost();
                if (h != null && (h.startsWith("192.168.") || h.endsWith(".local"))) return false;
                if (remoteMode && "lukpiesch-droid.github.io".equals(h) && u.getPath() != null && u.getPath().startsWith("/tobis-garagen/fern")) return false;
                try {
                    startActivity(new Intent(Intent.ACTION_VIEW, u));
                } catch (ActivityNotFoundException ignored) {
                }
                return true;
            }

            @Override
            public void onReceivedError(WebView v, WebResourceRequest r, WebResourceError e) {
                if (r.isForMainFrame()) {
                    loaded = false;
                    showOverlay("Steuerung nicht erreichbar.\nIst der ESP32 eingeschaltet?", true);
                }
            }

            @Override
            public void onPageFinished(WebView v, String url) {
                loaded = true;
            }
        });
        web.setWebChromeClient(new WebChromeClient() {
            @Override
            public boolean onShowFileChooser(WebView v, ValueCallback<Uri[]> cbk, FileChooserParams p) {
                if (fileCb != null) fileCb.onReceiveValue(null);
                fileCb = cbk;
                try {
                    startActivityForResult(p.createIntent(), REQ_FILE);
                } catch (ActivityNotFoundException ex) {
                    fileCb = null;
                    return false;
                }
                return true;
            }
        });
        web.addJavascriptInterface(new Bridge(), "TobiApp");
        root.addView(web, new FrameLayout.LayoutParams(-1, -1));

        overlay = new LinearLayout(this);
        overlay.setOrientation(LinearLayout.VERTICAL);
        overlay.setGravity(Gravity.CENTER);
        overlay.setBackgroundColor(BG);
        int pad = dp(28);
        overlay.setPadding(pad, pad, pad, pad);

        TextView title = new TextView(this);
        title.setText("Garage Tobi");
        title.setTextColor(0xFFE6EEFF);
        title.setTextSize(30);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        title.setGravity(Gravity.CENTER);
        overlay.addView(title);

        status = new TextView(this);
        status.setTextColor(0xFF9AA8C4);
        status.setTextSize(17);
        status.setGravity(Gravity.CENTER);
        status.setPadding(0, dp(14), 0, dp(26));
        overlay.addView(status);

        overlay.addView(button("Erneut verbinden", true, v -> connect()));
        remoteBtn = button("Über Internet öffnen", false, v -> openRemote());
        overlay.addView(remoteBtn);
        overlay.addView(button("WLAN-Einstellungen", false, v -> askSettings(false)));
        root.addView(overlay, new FrameLayout.LayoutParams(-1, -1));

        setContentView(root);

        if (prefs.getString("pass", "").isEmpty()) askSettings(true);
        else connect();
    }

    /** Von der Web-Oberfläche aufrufbar: Teilen über das Android-Teilen-Menü. */
    private class Bridge {
        @JavascriptInterface
        public void share(String text) {
            ui.post(() -> {
                Intent i = new Intent(Intent.ACTION_SEND);
                i.setType("text/plain");
                i.putExtra(Intent.EXTRA_TEXT, text);
                try {
                    startActivity(Intent.createChooser(i, "Teilen"));
                } catch (ActivityNotFoundException ignored) {
                }
            });
        }

        @JavascriptInterface
        public String version() {
            return appVersion();
        }

        /** Neueste App-Version über das Internet (5G/Heim-WLAN) abfragen, Ergebnis an tobiAppUpdate(). */
        @JavascriptInterface
        public void checkUpdate() {
            checkAppUpdate();
        }

        /** Neueste Firmware für ESP32 Nr. n von GitHub laden (übers Internet), Ergebnis an tobiFw(). */
        @JavascriptInterface
        public void fetchFirmware(String n) {
            fetchFw("2".equals(n) ? "2" : "1");
        }

        @JavascriptInterface
        public void openUrl(String u) {
            ui.post(() -> {
                try {
                    startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(u)));
                } catch (ActivityNotFoundException ignored) {
                }
            });
        }

        /** Persönlichen Fernzugriff-Link merken (für unterwegs, wenn „Tobias“ nicht erreichbar ist). */
        @JavascriptInterface
        public void saveRemote(String link) {
            if (link != null && link.startsWith("https://lukpiesch-droid.github.io/")) prefs.edit().putString("remote", link).apply();
            ui.post(() -> updateButtons());
        }

        /** Neue APK im Browser laden (läuft übers normale Internet, nicht über „Tobias“). */
        @JavascriptInterface
        public void openUpdate() {
            ui.post(() -> {
                try {
                    startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(APK_URL)));
                } catch (ActivityNotFoundException ignored) {
                }
            });
        }

        /** WLAN-Kennungen beider ESP32 merken ({"1":"aa:bb:..","2":".."}). */
        @JavascriptInterface
        public void setBss(String json) {
            try {
                org.json.JSONObject o = new org.json.JSONObject(json);
                SharedPreferences.Editor e = prefs.edit();
                if (o.has("1")) e.putString("bss1", o.getString("1"));
                if (o.has("2")) e.putString("bss2", o.getString("2"));
                e.apply();
            } catch (Exception ignored) {
            }
        }

        @JavascriptInterface
        public int pinned() {
            return prefs.getInt("pin", 0);
        }

        /** "0" automatisch, "1" ESP Haupttor, "2" ESP 3 Tore */
        @JavascriptInterface
        public void connectTo(String n) {
            int v = "1".equals(n) ? 1 : "2".equals(n) ? 2 : 0;
            prefs.edit().putInt("pin", v).apply();
            ui.post(() -> {
                loaded = false;
                connect();
            });
        }
    }

    String appVersion() {
        try {
            return getPackageManager().getPackageInfo(getPackageName(), 0).versionName;
        } catch (Exception e) {
            return "?";
        }
    }

    long appCode() {
        try {
            return getPackageManager().getPackageInfo(getPackageName(), 0).getLongVersionCode();
        } catch (Exception e) {
            return 0;
        }
    }

    private void jsResult(String json) {
        ui.post(() -> web.evaluateJavascript("window.tobiAppUpdate&&window.tobiAppUpdate(" + json + ")", null));
    }

    /** Die App hängt am WLAN „Tobias“ (ohne Internet) – für die Abfrage ein Internet-Netz anfordern. */
    void checkAppUpdate() {
        NetworkRequest req = new NetworkRequest.Builder()
                .addCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET)
                .addCapability(NetworkCapabilities.NET_CAPABILITY_VALIDATED)
                .build();
        final boolean[] done = {false};
        ConnectivityManager.NetworkCallback c = new ConnectivityManager.NetworkCallback() {
            @Override
            public void onAvailable(Network n) {
                if (done[0]) return;
                done[0] = true;
                final ConnectivityManager.NetworkCallback self = this;
                new Thread(() -> {
                    String res;
                    try {
                        java.net.HttpURLConnection h = (java.net.HttpURLConnection) n.openConnection(new java.net.URL(VER_URL + "?t=" + System.currentTimeMillis()));
                        h.setConnectTimeout(8000);
                        h.setReadTimeout(8000);
                        h.setUseCaches(false);
                        java.io.InputStream in = h.getInputStream();
                        java.io.ByteArrayOutputStream bo = new java.io.ByteArrayOutputStream();
                        byte[] b = new byte[2048];
                        int k;
                        while ((k = in.read(b)) > 0) bo.write(b, 0, k);
                        in.close();
                        org.json.JSONObject o = new org.json.JSONObject(bo.toString("UTF-8"));
                        org.json.JSONObject r = new org.json.JSONObject();
                        r.put("ok", true);
                        r.put("cur", appVersion());
                        r.put("curCode", appCode());
                        r.put("latest", o.optString("name"));
                        r.put("latestCode", o.optLong("code"));
                        res = r.toString();
                    } catch (Exception e) {
                        res = "{\"ok\":false,\"cur\":\"" + appVersion() + "\"}";
                    }
                    try {
                        cm.unregisterNetworkCallback(self);
                    } catch (Exception ignored) {
                    }
                    jsResult(res);
                }).start();
            }

            @Override
            public void onUnavailable() {
                jsResult("{\"ok\":false,\"cur\":\"" + appVersion() + "\",\"noNet\":true}");
            }
        };
        try {
            cm.requestNetwork(req, c, 10000);
        } catch (Exception e) {
            jsResult("{\"ok\":false,\"cur\":\"" + appVersion() + "\"}");
        }
    }

    static final String FW_MAN = "https://lukpiesch-droid.github.io/tobis-garagen/firmware/manifest.json";

    private void fwResult(String json) {
        ui.post(() -> web.evaluateJavascript("window.tobiFw&&window.tobiFw(" + json + ")", null));
    }

    private static byte[] readAll(java.io.InputStream in) throws java.io.IOException {
        java.io.ByteArrayOutputStream bo = new java.io.ByteArrayOutputStream();
        byte[] b = new byte[16384];
        int k;
        while ((k = in.read(b)) > 0) bo.write(b, 0, k);
        in.close();
        return bo.toByteArray();
    }

    /** Firmware-Datei über ein Netz mit Internet holen und per SHA-256 prüfen. */
    void fetchFw(String node) {
        NetworkRequest req = new NetworkRequest.Builder()
                .addCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET)
                .addCapability(NetworkCapabilities.NET_CAPABILITY_VALIDATED)
                .build();
        final boolean[] done = {false};
        ConnectivityManager.NetworkCallback c = new ConnectivityManager.NetworkCallback() {
            @Override
            public void onAvailable(Network n) {
                if (done[0]) return;
                done[0] = true;
                final ConnectivityManager.NetworkCallback self = this;
                new Thread(() -> {
                    String res;
                    try {
                        java.net.HttpURLConnection h = (java.net.HttpURLConnection) n.openConnection(new java.net.URL(FW_MAN + "?t=" + System.currentTimeMillis()));
                        h.setConnectTimeout(8000);
                        h.setReadTimeout(10000);
                        h.setUseCaches(false);
                        org.json.JSONObject man = new org.json.JSONObject(new String(readAll(h.getInputStream()), "UTF-8"));
                        org.json.JSONObject nd = man.getJSONObject("nodes").getJSONObject(node);
                        java.net.HttpURLConnection f = (java.net.HttpURLConnection) n.openConnection(new java.net.URL(nd.getString("url") + "?t=" + System.currentTimeMillis()));
                        f.setConnectTimeout(8000);
                        f.setReadTimeout(30000);
                        f.setUseCaches(false);
                        byte[] bin = readAll(f.getInputStream());
                        java.security.MessageDigest md = java.security.MessageDigest.getInstance("SHA-256");
                        byte[] d = md.digest(bin);
                        StringBuilder hx = new StringBuilder();
                        for (byte x : d) hx.append(String.format("%02x", x));
                        if (!hx.toString().equalsIgnoreCase(nd.getString("sha256"))) throw new Exception("Prüfsumme falsch");
                        org.json.JSONObject r = new org.json.JSONObject();
                        r.put("ok", true);
                        r.put("v", man.optString("version"));
                        r.put("name", nd.optString("file"));
                        r.put("notes", man.optString("notes"));
                        r.put("b64", android.util.Base64.encodeToString(bin, android.util.Base64.NO_WRAP));
                        res = r.toString();
                    } catch (Exception e) {
                        res = "{\"ok\":false,\"msg\":" + org.json.JSONObject.quote(e.getMessage() != null ? e.getMessage() : e.getClass().getSimpleName()) + "}";
                    }
                    try {
                        cm.unregisterNetworkCallback(self);
                    } catch (Exception ignored) {
                    }
                    fwResult(res);
                }).start();
            }

            @Override
            public void onUnavailable() {
                fwResult("{\"ok\":false,\"noNet\":true}");
            }
        };
        try {
            cm.requestNetwork(req, c, 10000);
        } catch (Exception e) {
            fwResult("{\"ok\":false,\"msg\":" + org.json.JSONObject.quote("Netz-Anfrage: " + e) + "}");
        }
    }

    private void updateButtons() {
        if (remoteBtn != null && overlay.getVisibility() == View.VISIBLE && remoteBtn.getVisibility() == View.VISIBLE
                && prefs.getString("remote", "").isEmpty()) remoteBtn.setVisibility(View.GONE);
    }

    /** Fernzugriff: App vom WLAN „Tobias“ lösen und die Fernzugriff-Seite übers Internet laden. */
    private void openRemote() {
        String link = prefs.getString("remote", "");
        if (link.isEmpty()) return;
        release();
        remoteMode = true;
        loaded = false;
        hideOverlay();
        web.loadUrl(link);
        scheduleLocalCheck();
    }

    private final Runnable localCheck = () -> {
        if (remoteMode && cb == null && hasWindowFocus()) connect(true);
        scheduleLocalCheck();
    };

    private void scheduleLocalCheck() {
        ui.removeCallbacks(localCheck);
        if (remoteMode) ui.postDelayed(localCheck, 60000);
    }

    private Button button(String text, boolean primary, View.OnClickListener l) {
        Button bt = new Button(this);
        bt.setText(text);
        bt.setAllCaps(false);
        bt.setTextSize(17);
        bt.setTextColor(primary ? Color.WHITE : 0xFFE6EEFF);
        GradientDrawable g = new GradientDrawable();
        g.setCornerRadius(dp(14));
        g.setColor(primary ? 0xFF2F6BFF : 0xFF16213A);
        bt.setBackground(g);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(dp(260), dp(54));
        lp.topMargin = dp(10);
        bt.setLayoutParams(lp);
        bt.setOnClickListener(l);
        return bt;
    }

    private int dp(int v) {
        return Math.round(v * getResources().getDisplayMetrics().density);
    }

    private String ssid() {
        return prefs.getString("ssid", "Tobias");
    }

    private String url() {
        return prefs.getString("url", "http://192.168.4.1/");
    }

    private void showOverlay(String msg, boolean buttons) {
        ui.post(() -> {
            status.setText(msg);
            for (int i = 2; i < overlay.getChildCount(); i++)
                overlay.getChildAt(i).setVisibility(buttons ? View.VISIBLE : View.GONE);
            overlay.setVisibility(View.VISIBLE);
            updateButtons();
        });
    }

    private void hideOverlay() {
        ui.post(() -> overlay.setVisibility(View.GONE));
    }

    private void release() {
        if (cb != null) {
            try {
                cm.unregisterNetworkCallback(cb);
            } catch (Exception ignored) {
            }
            cb = null;
        }
        cm.bindProcessToNetwork(null);
        net = null;
    }

    /** WLAN "Tobias" nur für diese App anfordern; 5G bleibt fürs restliche Handy aktiv. */
    private void connect() {
        connect(false);
    }

    private boolean hasRemote() {
        return !prefs.getString("remote", "").isEmpty();
    }

    /**
     * Mit „Tobias“ verbinden. Ist der Fernzugriff gespeichert und „Tobias“ nicht in Reichweite,
     * geht die App von selbst übers Internet. silent: im Fernzugriff im Hintergrund prüfen,
     * ob „Tobias“ wieder da ist – nur bei Erfolg wird umgeschaltet.
     */
    private void connect(boolean silent) {
        String pass = prefs.getString("pass", "");
        if (pass.isEmpty()) {
            askSettings(true);
            return;
        }
        if (silent) {
            if (cb != null) {
                try {
                    cm.unregisterNetworkCallback(cb);
                } catch (Exception ignored) {
                }
                cb = null;
            }
        } else {
            release();
            remoteMode = false;
        }
        if (!silent) showOverlay("Verbinde mit WLAN „" + ssid() + "“" + (prefs.getInt("pin", 0) == 1 ? " (ESP Haupttor)" : prefs.getInt("pin", 0) == 2 ? " (ESP 3 Tore)" : "") + " …", false);
        WifiNetworkSpecifier.Builder sb = new WifiNetworkSpecifier.Builder().setSsid(ssid());
        sb.setWpa2Passphrase(pass);
        int pin = prefs.getInt("pin", 0);
        String bss = pin == 1 ? prefs.getString("bss1", "") : pin == 2 ? prefs.getString("bss2", "") : "";
        String target = pin == 1 ? "ESP Haupttor" : pin == 2 ? "ESP 3 Tore" : null;
        if (!bss.isEmpty()) {
            try {
                sb.setBssid(MacAddress.fromString(bss));
            } catch (Exception ignored) {
                target = null;
            }
        } else target = null;
        final String targetName = target;
        NetworkRequest req = new NetworkRequest.Builder()
                .addTransportType(NetworkCapabilities.TRANSPORT_WIFI)
                .removeCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET)
                .setNetworkSpecifier(sb.build())
                .build();
        cb = new ConnectivityManager.NetworkCallback() {
            @Override
            public void onAvailable(Network n) {
                net = n;
                cm.bindProcessToNetwork(n);
                final boolean wasRemote = remoteMode;
                ui.post(() -> {
                    remoteMode = false;
                    hideOverlay();
                    if (!loaded || wasRemote) {
                        loaded = false;
                        web.loadUrl(url());
                    } else web.reload();
                });
            }

            @Override
            public void onUnavailable() {
                if (silent) { cb = null; return; }  // im Fernzugriff bleiben
                if (targetName != null) {
                    showOverlay(targetName + " nicht gefunden.\nZurück auf „Automatisch“ …", false);
                    prefs.edit().putInt("pin", 0).apply();
                    ui.postDelayed(MainActivity.this::connect, 1500);
                    return;
                }
                cb = null;
                if (silent) return;  // weiter im Fernzugriff
                if (hasRemote()) {
                    showOverlay("„" + ssid() + "“ nicht in Reichweite –\nverbinde über Internet …", false);
                    ui.postDelayed(MainActivity.this::openRemote, 600);
                    return;
                }
                showOverlay("WLAN „" + ssid() + "“ nicht gefunden.\nBist du in der Nähe der Garage?", true);
            }

            @Override
            public void onLost(Network n) {
                if (net != null && net.equals(n)) {
                    cm.bindProcessToNetwork(null);
                    net = null;
                    if (hasRemote()) {
                        showOverlay("„" + ssid() + "“ verloren –\nverbinde über Internet …", false);
                        ui.postDelayed(MainActivity.this::openRemote, 600);
                    } else showOverlay("Verbindung zu „" + ssid() + "“ verloren.", true);
                }
            }
        };
        try {
            cm.requestNetwork(req, cb, targetName != null ? 15000 : silent ? 6000 : hasRemote() ? 9000 : 30000);
        } catch (Exception e) {
            cb = null;
            showOverlay("WLAN konnte nicht angefordert werden:\n" + e.getMessage(), true);
        }
    }

    private void askSettings(boolean first) {
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        int p = dp(20);
        box.setPadding(p, dp(8), p, 0);

        final EditText ssid = new EditText(this);
        ssid.setHint("WLAN-Name");
        ssid.setText(ssid());
        ssid.setSingleLine(true);
        box.addView(ssid);

        final EditText pass = new EditText(this);
        pass.setHint("WLAN-Passwort");
        pass.setText(prefs.getString("pass", ""));
        pass.setSingleLine(true);
        pass.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_VISIBLE_PASSWORD);
        box.addView(pass);

        final EditText url = new EditText(this);
        url.setHint("Adresse");
        url.setText(url());
        url.setSingleLine(true);
        url.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI);
        box.addView(url);

        AlertDialog d = new AlertDialog.Builder(this)
                .setTitle(first ? "Garage Tobi einrichten" : "WLAN-Einstellungen")
                .setMessage("Zugangsdaten des Garagen-WLANs (wie auf dem QR-Blatt).")
                .setView(box)
                .setPositiveButton("Speichern", (dlg, w) -> {
                    String u = url.getText().toString().trim();
                    if (!u.startsWith("http")) u = "http://" + u;
                    if (!u.endsWith("/")) u = u + "/";
                    prefs.edit()
                            .putString("ssid", ssid.getText().toString().trim().isEmpty() ? "Tobias" : ssid.getText().toString().trim())
                            .putString("pass", pass.getText().toString())
                            .putString("url", u)
                            .apply();
                    loaded = false;
                    connect();
                })
                .setNegativeButton(first ? "Später" : "Abbrechen", (dlg, w) -> {
                    if (first) showOverlay("Bitte WLAN-Passwort eintragen.", true);
                })
                .create();
        d.show();
    }

    @Override
    protected void onActivityResult(int req, int res, Intent data) {
        if (req == REQ_FILE && fileCb != null) {
            fileCb.onReceiveValue(WebChromeClient.FileChooserParams.parseResult(res, data));
            fileCb = null;
            return;
        }
        super.onActivityResult(req, res, data);
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (prefs.getString("pass", "").isEmpty()) return;
        if (!remoteMode && net == null && cb == null) connect();
        else if (remoteMode && cb == null) connect(true);  // zurück zu „Tobias“, wenn wieder in Reichweite
    }

    @Override
    public void onBackPressed() {
        if (overlay.getVisibility() != View.VISIBLE && web.canGoBack()) web.goBack();
        else super.onBackPressed();
    }

    @Override
    protected void onDestroy() {
        release();
        web.destroy();
        super.onDestroy();
    }
}
