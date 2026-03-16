#include <WiFiS3.h>
#include <WiFiUdp.h>
#include <NTPClient.h>
#include <ArduinoJson.h>
#include <LiquidCrystal.h>
#include <DHT.h>

// LCD (16x2, 4-bit parallel)
LiquidCrystal lcd(12, 11, 10, 9, 8, 7);

// DHT22 
#define DHTPIN 2
#define DHTTYPE DHT22
DHT dht(DHTPIN, DHTTYPE);

float lastTempC = NAN;
float lastHumPct = NAN;

// WiFi / OASA 
// const char* WIFI_SSID = "iPhone – Kostas";
const char* WIFI_SSID = "wifi_name";
const char* WIFI_PASS = "wifi_key";

const char* HOST = "telematics.oasa.gr";
const int   PORT = 80;

const char* STOP_CODE = "10183" // PEIRAIAS;

WiFiClient client;

// ThingSpeak 
const char* TS_HOST = "api.thingspeak.com";
const int   TS_PORT = 80;
const char* TS_WRITE_API_KEY = "WRITE_API_KEY";
unsigned long lastTSsendMs = 0;
const unsigned long TS_SEND_EVERY_MS = 60000;

// NTP Time
// Ελλάδα: UTC+2 = 7200 (για θερινή ώρα: 10800)
WiFiUDP ntpUDP;
NTPClient timeClient(ntpUDP, "pool.ntp.org", 7200, 60000);

// ENV toggle
bool showTimeInEnv = false;
unsigned long lastEnvToggleMs = 0;
const unsigned long ENV_TOGGLE_MS = 10000;
unsigned long lastEnvRefreshMs = 0;
const unsigned long ENV_REFRESH_MS = 250;

// Route name cache
struct RouteCacheItem { String code; String name; };
static const int ROUTE_CACHE_MAX = 25;
RouteCacheItem routeCache[ROUTE_CACHE_MAX];
int routeCacheCount = 0;

String cacheGet(const String& code) {
  for (int i = 0; i < routeCacheCount; i++) {
    if (routeCache[i].code == code) return routeCache[i].name;
  }
  return "";
}
void cachePut(const String& code, const String& name) {
  if (code.length() == 0) return;

  for (int i = 0; i < routeCacheCount; i++) {
    if (routeCache[i].code == code) { routeCache[i].name = name; return; }
  }

  if (routeCacheCount < ROUTE_CACHE_MAX) {
    routeCache[routeCacheCount++] = {code, name};
    return;
  }
  for (int i = 1; i < ROUTE_CACHE_MAX; i++) routeCache[i - 1] = routeCache[i];
  routeCache[ROUTE_CACHE_MAX - 1] = {code, name};
}

// WiFi helpers
void ensureWiFi() {
  if (WiFi.status() == WL_CONNECTED) return;

  WiFi.disconnect();
  delay(200);
  WiFi.begin(WIFI_SSID, WIFI_PASS);

  unsigned long t0 = millis();
  while (WiFi.status() != WL_CONNECTED) {
    delay(300);
    if (millis() - t0 > 20000) {
      WiFi.disconnect();
      delay(200);
      WiFi.begin(WIFI_SSID, WIFI_PASS);
      t0 = millis();
    }
  }
}

// HTTP GET -> body (dechunked)
bool httpGetBody(const String& path, String& outBody) {
  outBody = "";

  client.stop();
  delay(20);

  bool connected = false;
  for (int attempt = 0; attempt < 2; attempt++) {
    if (client.connect(HOST, PORT)) { connected = true; break; }
    delay(150);
    client.stop();
    delay(20);
  }
  if (!connected) return false;

  client.print(String("GET ") + path + " HTTP/1.1\r\n");
  client.print(String("Host: ") + HOST + "\r\n");
  client.print("User-Agent: UNO-R4\r\n");
  client.print("Connection: close\r\n\r\n");

  String status = client.readStringUntil('\n');
  status.trim();
  if (status.indexOf("200") < 0) {
    while (client.connected() || client.available()) {
      while (client.available()) client.read();
      delay(5);
    }
    client.stop();
    return false;
  }

  bool chunked = false;
  while (client.connected()) {
    String h = client.readStringUntil('\n');
    if (h == "\r" || h.length() == 0) break;
    h.trim();
    if (h.startsWith("Transfer-Encoding:") && h.indexOf("chunked") >= 0) chunked = true;
  }

  outBody.reserve(8192);

  if (chunked) {
    while (client.connected()) {
      String line = client.readStringUntil('\n');
      line.trim();
      if (line.length() == 0) continue;

      int chunkSize = (int)strtol(line.c_str(), nullptr, 16);
      if (chunkSize <= 0) break;

      int remaining = chunkSize;
      while (remaining > 0) {
        unsigned long t0 = millis();
        while (!client.available()) {
          if (millis() - t0 > 5000) { client.stop(); return false; }
          delay(1);
        }

        char buf[129];
        int toRead = (remaining > 128) ? 128 : remaining;
        int n = client.readBytes(buf, toRead);
        if (n <= 0) { client.stop(); return false; }
        buf[n] = '\0';
        outBody += buf;
        remaining -= n;
      }
      client.readStringUntil('\n');
    }
  } else {
    unsigned long last = millis();
    while (client.connected() || client.available()) {
      while (client.available()) {
        outBody += (char)client.read();
        last = millis();
      }
      if (millis() - last > 8000) break;
      delay(5);
    }
  }

  client.stop();
  outBody.trim();
  return outBody.length() > 0;
}

// API: getRouteName
String getRouteNameCached(const String& routeCode) {
  String cached = cacheGet(routeCode);
  if (cached.length() > 0) return cached;

  String body;
  String path = "/api/?act=getRouteName&p1=" + routeCode;

  if (!httpGetBody(path, body)) {
    String fallback = "route " + routeCode;
    cachePut(routeCode, fallback);
    return fallback;
  }

  body.trim();
  if (body.length() == 0) {
    String fallback = "route " + routeCode;
    cachePut(routeCode, fallback);
    return fallback;
  }

  if (body[0] == '[' || body[0] == '{' || body[0] == '\"') {
    DynamicJsonDocument doc(8192);
    if (!deserializeJson(doc, body)) {
      if (doc.is<JsonArray>() && doc.size() > 0) {
        JsonObject o = doc[0];
        const char* descr = o["route_descr"] | "";
        const char* eng   = o["route_departure_eng"] | "";
        String name = (strlen(eng) ? String(eng) : String(descr));
        name.trim();
        if (name.length() > 0) { cachePut(routeCode, name); return name; }
      }
      if (doc.is<JsonObject>()) {
        const char* descr = doc["route_descr"] | "";
        const char* eng   = doc["route_departure_eng"] | "";
        String name = (strlen(eng) ? String(eng) : String(descr));
        name.trim();
        if (name.length() > 0) { cachePut(routeCode, name); return name; }
      }
    }
  }

  if (body.startsWith("\"") && body.endsWith("\"") && body.length() >= 2) {
    body = body.substring(1, body.length() - 1);
  }
  body.replace("\\\"", "\"");
  body.trim();
  if (body.length() == 0) body = "route " + routeCode;

  cachePut(routeCode, body);
  return body;
}

// Arrivals
struct Arrival { String routeCode; String routeName; int minutes; };
Arrival top2[2];
bool haveArrivals = false;

unsigned long lastFetchMs = 0;
const unsigned long FETCH_EVERY_MS = 30000;

void setTop2Default() {
  top2[0] = {"", "", 0};
  top2[1] = {"", "", 0};
  haveArrivals = false;
}

void maybeUpdateTop2(const String& routeCode, int minutes) {
  if (minutes <= 0 || routeCode.length() == 0) return;

  for (int i = 0; i < 2; i++) {
    if (top2[i].routeCode == routeCode) {
      if (minutes < top2[i].minutes) top2[i].minutes = minutes;
      return;
    }
  }

  if (!haveArrivals) {
    top2[0] = {routeCode, "", minutes};
    top2[1] = {"", "", 0};
    haveArrivals = true;
    return;
  }

  if (top2[0].routeCode.length() == 0) {
    top2[0] = {routeCode, "", minutes};
    haveArrivals = true;
    return;
  }

  if (top2[1].routeCode.length() == 0) {
    if (minutes < top2[0].minutes) {
      top2[1] = top2[0];
      top2[0] = {routeCode, "", minutes};
    } else {
      top2[1] = {routeCode, "", minutes};
    }
    haveArrivals = true;
    return;
  }

  if (minutes < top2[0].minutes) {
    top2[1] = top2[0];
    top2[0] = {routeCode, "", minutes};
  } else if (minutes < top2[1].minutes) {
    top2[1] = {routeCode, "", minutes};
  }
}

void fetchArrivalsTop2() {
  ensureWiFi();

  String body;
  String path = String("/api/?act=getStopArrivals&p1=") + STOP_CODE;

  if (!httpGetBody(path, body)) { setTop2Default(); return; }

  DynamicJsonDocument doc(24576);
  DeserializationError err = deserializeJson(doc, body);
  if (err || !doc.is<JsonArray>()) { setTop2Default(); return; }

  setTop2Default();

  JsonArray arr = doc.as<JsonArray>();
  for (JsonObject o : arr) {
    String routeCode = String((const char*)(o["route_code"] | ""));
    int minutes = atoi((const char*)(o["btime2"] | "0"));
    maybeUpdateTop2(routeCode, minutes);
  }

  for (int i = 0; i < 2; i++) {
    if (top2[i].routeCode.length() > 0) {
      top2[i].routeName = getRouteNameCached(top2[i].routeCode);
    }
  }
}

// LCD
void lcdPrintLine(int row, const String& text) {
  lcd.setCursor(0, row);
  String s = text;
  if (s.length() > 16) s = s.substring(0, 16);
  while (s.length() < 16) s += ' ';
  lcd.print(s);
}

String shortLabel(const String& routeName, const String& routeCode) {
  int dash = routeName.indexOf(" - ");
  String s = (dash > 0) ? routeName.substring(0, dash) : routeName;
  s.trim();
  if (s.length() == 0) s = routeCode;
  s.toUpperCase();

  String clean;
  for (int i = 0; i < s.length(); i++) {
    char c = s[i];
    if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ') clean += c;
  }
  clean.trim();
  if (clean.length() == 0) clean = routeCode;
  if (clean.length() > 12) clean = clean.substring(0, 12);
  return clean;
}

void showBusesScreen() {
  if (!haveArrivals || top2[0].routeCode.length() == 0) {
    lcdPrintLine(0, "No arrivals");
    lcdPrintLine(1, "Stop " + String(STOP_CODE));
    return;
  }

  String l0 = shortLabel(top2[0].routeName, top2[0].routeCode);
  String line0 = l0;
  while (line0.length() < 13) line0 += ' ';
  line0 += String(top2[0].minutes) + "m";
  lcdPrintLine(0, line0);

  if (top2[1].routeCode.length() == 0) {
    lcdPrintLine(1, "Only 1 arrival");
    return;
  }

  String l1 = shortLabel(top2[1].routeName, top2[1].routeCode);
  String line1 = l1;
  while (line1.length() < 13) line1 += ' ';
  line1 += String(top2[1].minutes) + "m";
  lcdPrintLine(1, line1);
}

// ENV + Time
void getSampleEnv(float& tempC, float& humPct) {
  float h = dht.readHumidity();
  float t = dht.readTemperature();

  if (!isnan(t)) lastTempC = t;
  if (!isnan(h)) lastHumPct = h;

  if (isnan(lastTempC) || isnan(lastHumPct)) { tempC = 0; humPct = 0; return; }
  tempC = lastTempC;
  humPct = lastHumPct;
}

float heatIndexC(float tempC, float humPct) {
  float tF = tempC * 9.0f / 5.0f + 32.0f;
  float hiF = dht.computeHeatIndex(tF, humPct);
  return (hiF - 32.0f) * 5.0f / 9.0f;
}

int nextBusMin() {
  if (haveArrivals && top2[0].routeCode.length() > 0) return top2[0].minutes;
  return 0;
}

const char* dayName(int d) {
  switch (d) {
    case 0: return "Sun";
    case 1: return "Mon";
    case 2: return "Tue";
    case 3: return "Wed";
    case 4: return "Thu";
    case 5: return "Fri";
    case 6: return "Sat";
    default: return "---";
  }
}

void epochToDayMonth(unsigned long epoch, unsigned& day, unsigned& month, int& dow) {
  unsigned long days = epoch / 86400UL;

  // day of week (1970-01-01 Thu)
  dow = (int)((days + 4) % 7);

  // civil-from-days (UTC)
  long z = (long)days + 719468L;
  long era = (z >= 0 ? z : z - 146096L) / 146097L;
  unsigned doe = (unsigned)(z - era * 146097L);
  unsigned yoe = (doe - doe/1460 + doe/36524 - doe/146096) / 365;
  long y = (long)yoe + era * 400;
  unsigned doy = doe - (365*yoe + yoe/4 - yoe/100);
  unsigned mp = (5*doy + 2) / 153;
  unsigned d = doy - (153*mp + 2)/5 + 1;
  unsigned m = mp + (mp < 10 ? 3 : -9);
  y += (m <= 2);

  (void)y; // δεν το εμφανίζουμε
  month = m;
}

void showEnvScreen() {
  unsigned long now = millis();

  if (now - lastEnvToggleMs >= ENV_TOGGLE_MS) {
    lastEnvToggleMs = now;
    showTimeInEnv = !showTimeInEnv;
  }

  if (!showTimeInEnv) {
    float tempC, hum;
    getSampleEnv(tempC, hum);

    char buf0[17];
    char buf1[17];
    snprintf(buf0, sizeof(buf0), "Temp:%5.1f%cC", tempC, (char)223);
    snprintf(buf1, sizeof(buf1), "Hum :%5.1f %%", hum);

    lcdPrintLine(0, String(buf0));
    lcdPrintLine(1, String(buf1));
  } else {
    timeClient.update();
    int hh = timeClient.getHours();
    int mm = timeClient.getMinutes();

    unsigned day, month;
    int dow;
    epochToDayMonth(timeClient.getEpochTime(), day, month, dow);

    char buf0[17];
    char buf1[17];
    snprintf(buf0, sizeof(buf0), "Time %02d:%02d", hh, mm);
    snprintf(buf1, sizeof(buf1), "%s %02u/%02u", dayName(dow), day, month);

    lcdPrintLine(0, String(buf0));
    lcdPrintLine(1, String(buf1));
  }
}

// ThingSpeak Fields 1..5
bool sendToThingSpeak(float tempC, float humPct) {
  if (WiFi.status() != WL_CONNECTED) return false;
  if (isnan(tempC) || isnan(humPct)) return false;

  float hiC = heatIndexC(tempC, humPct);
  int rssi  = WiFi.RSSI();
  int nb    = nextBusMin();

  WiFiClient ts;
  if (!ts.connect(TS_HOST, TS_PORT)) return false;

  String path = "/update?api_key=";
  path += TS_WRITE_API_KEY;
  path += "&field1=" + String(tempC, 1);
  path += "&field2=" + String(humPct, 1);
  path += "&field3=" + String(hiC, 1);
  path += "&field4=" + String(rssi);
  path += "&field5=" + String(nb);

  ts.print(String("GET ") + path + " HTTP/1.1\r\n");
  ts.print(String("Host: ") + TS_HOST + "\r\n");
  ts.print("Connection: close\r\n\r\n");

  String status = ts.readStringUntil('\n');
  status.trim();
  ts.stop();
  return (status.indexOf("200") >= 0);
}

// Screen switching
enum ScreenMode { SCREEN_BUSES, SCREEN_ENV };
ScreenMode screen = SCREEN_BUSES;

unsigned long lastSwitchMs = 0;
const unsigned long SWITCH_EVERY_MS = 20000;

// Arduino entrypoints
void setup() {
  lcd.begin(16, 2);
  lcd.clear();
  lcdPrintLine(0, "OASA Telematics");
  lcdPrintLine(1, "Booting...");

  Serial.begin(115200);
  delay(800);

  dht.begin();

  lcdPrintLine(1, "WiFi connecting");
  ensureWiFi();

  timeClient.begin();
  timeClient.update();

  fetchArrivalsTop2();
  lastFetchMs = millis();

  screen = SCREEN_BUSES;
  showBusesScreen();
  lastSwitchMs = millis();

  lastTSsendMs = millis();
  lastEnvToggleMs = millis();
  lastEnvRefreshMs = 0;
}

void loop() {
  unsigned long now = millis();

  // OASA refresh
  if (now - lastFetchMs >= FETCH_EVERY_MS) {
    fetchArrivalsTop2();
    lastFetchMs = now;
    if (screen == SCREEN_BUSES) showBusesScreen();
  }

  // switch main screen
  if (now - lastSwitchMs >= SWITCH_EVERY_MS) {
    lastSwitchMs = now;
    screen = (screen == SCREEN_BUSES) ? SCREEN_ENV : SCREEN_BUSES;

    if (screen == SCREEN_BUSES) {
      showBusesScreen();
    } else {
      lastEnvToggleMs = millis();
      showTimeInEnv = false;
      showEnvScreen();
    }
  }

  // keep updating ENV screen so 5s toggle works
  if (screen == SCREEN_ENV && (now - lastEnvRefreshMs >= ENV_REFRESH_MS)) {
    lastEnvRefreshMs = now;
    showEnvScreen();
  }

  // WiFi keep alive
  if (WiFi.status() != WL_CONNECTED) ensureWiFi();

  // ThingSpeak every 60s
  if (now - lastTSsendMs >= TS_SEND_EVERY_MS) {
    lastTSsendMs = now;
    float t, h;
    getSampleEnv(t, h);
    sendToThingSpeak(t, h);
  }

  delay(50);
}
