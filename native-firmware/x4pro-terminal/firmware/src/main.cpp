/**
 * XTeInk X4 Pro Terminal
 *
 * Port of maddiedreese/xteink-terminal to the Xteink X4 Pro (ESP32-S3).
 *
 * Two ways to put text on the e-ink screen:
 *   1. Open http://<device-ip>/ in any browser and type. The page sends the
 *      text as you type and the reader shows it.
 *   2. Run the original tmux bridge (mac-bridge/x4_tmux_bridge.py), which
 *      POSTs terminal frames to /frame. The protocol is unchanged.
 *
 * Display bring-up goes through the FreeInk SDK, which holds the X4 Pro's
 * confirmed pinout and picks the right panel driver (SSD1677 / UC8179 /
 * UC8279) for this unit's production batch.
 *
 * Buttons: Right = full refresh (clears ghosting). Left = toggle large text.
 */

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiManager.h>
#include <WebServer.h>
#include <ArduinoJson.h>
#include <Adafruit_GFX.h>
#include <BoardConfig.h>
#include <EInkDisplay.h>
#include <XteinkDetect.h>

// ============================================================================
// CONFIGURATION
// ============================================================================

const char* AP_NAME = "X4-Terminal-Setup";
const int HTTP_PORT = 80;

// X4 Pro buttons (active-low, from the FreeInk X4 Pro profile).
// Left (GPIO0) is also the boot strap: holding it while powering on enters
// the ESP32-S3 download mode, which is how you re-flash from a bad state.
#define BTN_LEFT 0
#define BTN_RIGHT 7

// ============================================================================
// DISPLAY
// ============================================================================

// Pins passed here are ignored: the SDK reads them from the active board profile.
EInkDisplay display(-1, -1, -1, -1, -1, -1);

const uint16_t DISPLAY_WIDTH = 800;
const uint16_t DISPLAY_HEIGHT = 480;

// Draw into a 1-bit canvas, then copy it into the display framebuffer.
// Both use the same layout: 100 bytes per row, MSB = leftmost pixel, 1 = white.
GFXcanvas1 canvas(DISPLAY_WIDTH, DISPLAY_HEIGHT);
const uint16_t WHITE = 1;
const uint16_t BLACK = 0;

// Text grid. Scale 2 gives 65 x 28 cells, so the tmux bridge's default
// --cols 56 --rows 28 fits. Scale 3 is the "large text" mode.
uint8_t textScale = 2;
const uint8_t LEFT_MARGIN = 8;
const uint8_t TOP_MARGIN = 12;
const uint8_t MAX_ROWS_ALLOC = 64;

uint8_t charWidth() { return 6 * textScale; }
uint8_t charHeight() { return 8 * textScale; }
uint8_t maxCols() { return (DISPLAY_WIDTH - LEFT_MARGIN * 2) / charWidth(); }
uint8_t maxRows() { return min<int>(MAX_ROWS_ALLOC, (DISPLAY_HEIGHT - TOP_MARGIN * 2) / charHeight()); }

// ============================================================================
// STATE
// ============================================================================

WebServer server(HTTP_PORT);

String rows[MAX_ROWS_ALLOC];
uint8_t rowCount = 0;
int16_t cursorX = -1;  // -1 = no cursor
int16_t cursorY = -1;
String lastText;        // last text from the web page, re-wrapped on scale change
bool textMode = false;  // true when content came from the web page

bool frameReceived = false;
bool frameDirty = true;
bool fullRefreshNeeded = true;
bool displayReady = false;
unsigned long lastFrameAt = 0;
unsigned long lastDisplayUpdate = 0;
uint16_t fastRefreshCount = 0;

const unsigned long MIN_FULL_REFRESH_INTERVAL = 1800;
const unsigned long MIN_FAST_REFRESH_INTERVAL = 400;
const uint16_t FULL_REFRESH_EVERY = 40;  // fast refreshes before a ghost-clearing full one
const unsigned long WIFI_CHECK_INTERVAL = 180000;
unsigned long lastWiFiCheck = 0;

// ============================================================================
// DRAWING
// ============================================================================

void pushCanvas(EInkDisplay::RefreshMode mode) {
    uint8_t* fb = display.getFrameBuffer();
    if (!fb || !canvas.getBuffer()) return;
    memcpy(fb, canvas.getBuffer(), display.getBufferSize());
    display.displayBuffer(mode);
}

void showMessage(const char* line1, const char* line2 = nullptr, const char* line3 = nullptr) {
    if (!displayReady) return;
    canvas.fillScreen(WHITE);
    canvas.setTextColor(BLACK);
    canvas.setTextWrap(false);
    canvas.setTextSize(4);
    canvas.setCursor(40, 150);
    canvas.print(line1);
    if (line2) {
        canvas.setTextSize(3);
        canvas.setCursor(40, 230);
        canvas.print(line2);
    }
    if (line3) {
        canvas.setTextSize(3);
        canvas.setCursor(40, 280);
        canvas.print(line3);
    }
    pushCanvas(EInkDisplay::FULL_REFRESH);
    fullRefreshNeeded = true;
}

void drawWaitingScreen() {
    canvas.setTextColor(BLACK);
    canvas.setTextSize(4);
    canvas.setCursor(40, 110);
    canvas.print("X4 Pro Terminal");
    canvas.setTextSize(3);
    canvas.setCursor(40, 190);
    canvas.print("Type at:");
    canvas.setCursor(40, 240);
    canvas.print("http://");
    canvas.print(WiFi.localIP());
    canvas.setTextSize(2);
    canvas.setCursor(40, 320);
    canvas.print("or run the tmux bridge (POST /frame)");
    canvas.setCursor(40, 350);
    canvas.print("Right button: full refresh   Left: text size");
}

void drawRows() {
    canvas.setTextColor(BLACK);
    canvas.setTextSize(textScale);
    canvas.setTextWrap(false);
    const uint8_t cw = charWidth(), ch = charHeight();
    for (uint8_t r = 0; r < rowCount && r < maxRows(); r++) {
        canvas.setCursor(LEFT_MARGIN, TOP_MARGIN + r * ch);
        canvas.print(rows[r]);
    }
    if (cursorX >= 0 && cursorY >= 0 && cursorY < maxRows() && cursorX < maxCols()) {
        // Underline cursor: cheap to redraw and easy to see on e-ink.
        int x = LEFT_MARGIN + cursorX * cw;
        int y = TOP_MARGIN + cursorY * ch + ch - 3;
        canvas.fillRect(x, y, cw - 1, 2, BLACK);
    }
}

void drawScreen(bool force = false) {
    if (!displayReady) return;
    if (!frameDirty && !force) return;

    unsigned long now = millis();
    bool useFull = force || fullRefreshNeeded || fastRefreshCount >= FULL_REFRESH_EVERY;
    unsigned long minInterval = useFull ? MIN_FULL_REFRESH_INTERVAL : MIN_FAST_REFRESH_INTERVAL;
    if (!force && now - lastDisplayUpdate < minInterval) return;  // coalesce bursts of typing
    lastDisplayUpdate = now;

    canvas.fillScreen(WHITE);
    if (frameReceived) {
        drawRows();
    } else {
        drawWaitingScreen();
    }

    pushCanvas(useFull ? EInkDisplay::FULL_REFRESH : EInkDisplay::FAST_REFRESH);
    fastRefreshCount = useFull ? 0 : fastRefreshCount + 1;
    frameDirty = false;
    fullRefreshNeeded = false;
}

// ============================================================================
// CONTENT
// ============================================================================

String cleanLine(const String& input) {
    String line = input;
    line.replace("\r", "");
    line.replace("\t", "    ");
    // The built-in font is ASCII; swap common Unicode punctuation for look-alikes.
    line.replace("\xE2\x80\x98", "'");
    line.replace("\xE2\x80\x99", "'");
    line.replace("\xE2\x80\x9C", "\"");
    line.replace("\xE2\x80\x9D", "\"");
    line.replace("\xE2\x80\x94", "--");
    line.replace("\xE2\x80\x93", "-");
    line.replace("\xE2\x80\xA6", "...");
    return line;
}

// Word-wrap free text into rows. Keeps the last screenful so new lines stay visible.
void setTextContent(const String& text) {
    lastText = text;
    textMode = true;
    const uint8_t cols = maxCols(), maxR = maxRows();

    String wrapped[MAX_ROWS_ALLOC];
    uint8_t count = 0;
    auto push = [&](const String& s) {
        if (count < MAX_ROWS_ALLOC) {
            wrapped[count++] = s;
        } else {  // scroll: drop the oldest row
            for (uint8_t i = 1; i < MAX_ROWS_ALLOC; i++) wrapped[i - 1] = wrapped[i];
            wrapped[MAX_ROWS_ALLOC - 1] = s;
        }
    };

    String clean = cleanLine(text);
    int start = 0;
    while (start <= (int)clean.length()) {
        int nl = clean.indexOf('\n', start);
        String para = clean.substring(start, nl < 0 ? clean.length() : nl);
        if (para.length() == 0) push("");
        while (para.length() > 0) {
            if (para.length() <= cols) {
                push(para);
                break;
            }
            int cut = para.lastIndexOf(' ', cols);
            if (cut <= 0) cut = cols;  // one long word: hard break
            push(para.substring(0, cut));
            para = para.substring(cut);
            if (para.startsWith(" ")) para = para.substring(1);
        }
        if (nl < 0) break;
        start = nl + 1;
    }

    uint8_t first = count > maxR ? count - maxR : 0;
    rowCount = count - first;
    for (uint8_t i = 0; i < rowCount; i++) rows[i] = wrapped[first + i];

    // Cursor sits after the last character.
    cursorY = rowCount > 0 ? rowCount - 1 : 0;
    cursorX = rowCount > 0 ? min<int>(rows[cursorY].length(), cols - 1) : 0;

    if (!frameReceived) fullRefreshNeeded = true;
    frameReceived = true;
    frameDirty = true;
    lastFrameAt = millis();
}

// Terminal frame from the tmux bridge: rows are pre-wrapped.
bool applyFrameJson(JsonDocument& doc) {
    JsonArray incoming = doc["rows"].as<JsonArray>();
    if (incoming.isNull()) return false;

    textMode = false;
    const uint8_t cols = maxCols(), maxR = maxRows();
    // If the frame is taller than the screen, keep the newest (bottom) rows,
    // since that is where the shell prompt and latest output live.
    const int skip = max<int>(0, (int)incoming.size() - maxR);
    int index = 0;
    uint8_t count = 0;
    for (JsonVariant v : incoming) {
        if (index++ < skip) continue;
        if (count >= maxR) break;
        String line = cleanLine(v.as<String>());
        if (line.length() > cols) line = line.substring(0, cols);
        rows[count++] = line;
    }
    rowCount = count;

    JsonArray cursor = doc["cursor"].as<JsonArray>();
    if (!cursor.isNull() && cursor.size() >= 2) {
        cursorX = min<int>(cursor[0] | 0, cols - 1);
        cursorY = (cursor[1] | 0) - skip;
        if (cursorY < 0 || cursorY >= maxR) cursorX = cursorY = -1;
    } else {
        cursorX = cursorY = -1;
    }

    if (!frameReceived) fullRefreshNeeded = true;
    frameReceived = true;
    frameDirty = true;
    lastFrameAt = millis();
    return true;
}

// ============================================================================
// WEB PAGE
// ============================================================================

const char INDEX_HTML[] PROGMEM = R"HTML(<!doctype html>
<html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>X4 Pro</title>
<style>
 body{margin:0;font:16px -apple-system,system-ui,sans-serif;background:#f4f2ee;color:#111}
 header{display:flex;justify-content:space-between;align-items:center;padding:12px 16px}
 h1{font-size:17px;margin:0}
 #st{font-size:13px;color:#666}
 textarea{box-sizing:border-box;width:calc(100% - 32px);margin:0 16px;height:70vh;padding:14px;
  font:16px ui-monospace,Menlo,monospace;border:1px solid #ccc;border-radius:10px;background:#fff;resize:vertical}
 .row{display:flex;gap:8px;padding:12px 16px}
 button{font:inherit;padding:8px 14px;border-radius:8px;border:1px solid #bbb;background:#fff;cursor:pointer}
</style></head><body>
<header><h1>X4 Pro Terminal</h1><span id="st">ready</span></header>
<textarea id="t" autofocus placeholder="Type here. It shows up on the reader."></textarea>
<div class="row">
 <button id="clr">Clear</button><button id="full">Full refresh</button><button id="size">Text size</button>
</div>
<script>
const t=document.getElementById('t'),st=document.getElementById('st');
let timer=null,busy=false,again=false;
try{t.value=localStorage.getItem('x4text')||''}catch(e){}
async function send(){
 if(busy){again=true;return}
 busy=true;st.textContent='sending...';
 try{await fetch('/text',{method:'POST',headers:{'Content-Type':'text/plain'},body:t.value});st.textContent='on reader'}
 catch(e){st.textContent='reader unreachable'}
 busy=false;if(again){again=false;send()}
}
t.addEventListener('input',()=>{try{localStorage.setItem('x4text',t.value)}catch(e){}
 clearTimeout(timer);timer=setTimeout(send,500)});
document.getElementById('clr').onclick=()=>{t.value='';try{localStorage.setItem('x4text','')}catch(e){};send();t.focus()};
document.getElementById('full').onclick=()=>fetch('/refresh',{method:'POST'});
document.getElementById('size').onclick=()=>fetch('/size',{method:'POST'});
if(t.value)send();
</script></body></html>)HTML";

// ============================================================================
// HTTP HANDLERS
// ============================================================================

void handleRoot() { server.send(200, "text/html", INDEX_HTML); }

void handleStatus() {
    JsonDocument doc;
    doc["ok"] = true;
    doc["device"] = "xteink_x4_pro";
    doc["controller"] = displayReady ? display.getControllerName() : "none";
    doc["ip"] = WiFi.localIP().toString();
    doc["port"] = HTTP_PORT;
    doc["cols"] = maxCols();
    doc["rows"] = maxRows();
    doc["textScale"] = textScale;
    doc["lastFrameMs"] = lastFrameAt;
    String body;
    serializeJson(doc, body);
    server.send(200, "application/json", body);
}

void handleFrame() {
    if (!server.hasArg("plain")) {
        server.send(400, "text/plain", "Missing JSON body\n");
        return;
    }
    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, server.arg("plain"));
    if (err) {
        server.send(400, "text/plain", String("JSON error: ") + err.c_str() + "\n");
        return;
    }
    if (!applyFrameJson(doc)) {
        server.send(400, "text/plain", "Expected rows array\n");
        return;
    }
    server.send(204, "text/plain", "");
}

void handleText() {
    setTextContent(server.hasArg("plain") ? server.arg("plain") : String());
    server.send(204, "text/plain", "");
}

void handleRefresh() {
    fullRefreshNeeded = true;
    frameDirty = true;
    server.send(204, "text/plain", "");
}

void toggleTextSize() {
    textScale = textScale == 2 ? 3 : 2;
    if (textMode) setTextContent(lastText);
    fullRefreshNeeded = true;
    frameDirty = true;
}

void handleSize() {
    toggleTextSize();
    server.send(204, "text/plain", "");
}

void handleResetWiFi() {
    server.send(200, "text/plain", "Clearing WiFi settings and rebooting...\n");
    delay(250);
    WiFiManager wm;
    wm.resetSettings();
    ESP.restart();
}

void startServer() {
    server.on("/", HTTP_GET, handleRoot);
    server.on("/status", HTTP_GET, handleStatus);
    server.on("/frame", HTTP_POST, handleFrame);
    server.on("/text", HTTP_POST, handleText);
    server.on("/refresh", HTTP_POST, handleRefresh);
    server.on("/size", HTTP_POST, handleSize);
    server.on("/reset-wifi", HTTP_GET, handleResetWiFi);
    server.onNotFound([]() { server.send(404, "text/plain", "Not found\n"); });
    server.begin();
    Serial.printf("HTTP server at http://%s/\n", WiFi.localIP().toString().c_str());
}

void ensureWiFi() {
    if (WiFi.status() == WL_CONNECTED) return;
    Serial.println("WiFi lost; starting setup portal");
    showMessage("WiFi lost", "Join this network:", AP_NAME);
    WiFiManager wm;
    wm.setConfigPortalTimeout(300);
    if (!wm.startConfigPortal(AP_NAME)) ESP.restart();
    frameReceived = false;
    fullRefreshNeeded = true;
    frameDirty = true;
    startServer();
}

// ============================================================================
// BUTTONS
// ============================================================================

struct Button {
    uint8_t pin;
    bool last = true;
    unsigned long changedAt = 0;
};
Button leftBtn{BTN_LEFT}, rightBtn{BTN_RIGHT};

bool pressed(Button& b) {
    bool level = digitalRead(b.pin);  // active-low
    unsigned long now = millis();
    if (level != b.last && now - b.changedAt > 40) {
        b.last = level;
        b.changedAt = now;
        return level == LOW;
    }
    return false;
}

// ============================================================================
// SETUP / LOOP
// ============================================================================

void setup() {
    BoardConfig::holdPowerRails();  // keep the board's power rails on, as CrossPoint does

    Serial.begin(115200);
    delay(300);
    Serial.println("\nXTeInk X4 Pro Terminal");

    pinMode(BTN_LEFT, INPUT_PULLUP);
    pinMode(BTN_RIGHT, INPUT_PULLUP);

    // Pick the panel driver for this unit's batch, then bring up the display
    // first so setup instructions show on screen.
    if (freeink::applyXteinkDisplayController()) {
        Serial.println("Panel: UltraChip variant detected");
    }
    display.begin();
    displayReady = display.framebufferReady();
    Serial.printf("Display: %s (%s)\n", display.getControllerName(), displayReady ? "ok" : "no framebuffer");

    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);

    WiFiManager wm;
    wm.setConfigPortalTimeout(300);
    wm.setAPCallback([](WiFiManager*) { showMessage("WiFi setup", "Join this network:", AP_NAME); });
    if (!wm.autoConnect(AP_NAME)) {
        showMessage("WiFi failed", "Rebooting...");
        delay(3000);
        ESP.restart();
    }

    Serial.printf("WiFi connected: %s\n", WiFi.localIP().toString().c_str());
    WiFi.setSleep(false);
    startServer();
    drawScreen(true);
}

void loop() {
    server.handleClient();

    if (pressed(rightBtn)) {
        fullRefreshNeeded = true;
        frameDirty = true;
    }
    if (pressed(leftBtn)) toggleTextSize();

    if (millis() - lastWiFiCheck > WIFI_CHECK_INTERVAL) {
        lastWiFiCheck = millis();
        ensureWiFi();
    }

    drawScreen();
    delay(5);
}
