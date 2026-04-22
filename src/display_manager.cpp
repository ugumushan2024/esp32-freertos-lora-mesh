#include "display_manager.h"
#include "mesh_protocol.h"
#include "lora_utils.h"
#include "chat_history.h"
#include <U8g2lib.h>
#include <Wire.h>

// ==================== FreeRTOS HANDLE'LARI ====================
QueueHandle_t  xDisplayQueue    = NULL;
TaskHandle_t   displayTaskHandle = NULL;

// ==================== U8g2 FULL BUFFER INSTANCE ====================
#ifdef OLED_USE_SH1106
    static U8G2_SH1106_128X64_NONAME_F_HW_I2C u8g2(
        U8G2_R0, U8X8_PIN_NONE, OLED_SCL_PIN, OLED_SDA_PIN);
#else
    static U8G2_SSD1306_128X64_NONAME_F_HW_I2C u8g2(
        U8G2_R0, U8X8_PIN_NONE, OLED_SCL_PIN, OLED_SDA_PIN);
#endif

// ==================== BUTON DİZİSİ ====================
static Button buttons[BTN_COUNT] = {
    { BTN_LEFT_PIN,   true, true, 0, false },
    { BTN_RIGHT_PIN,  true, true, 0, false },
    { BTN_OK_PIN,     true, true, 0, false },
    { BTN_CANCEL_PIN, true, true, 0, false }
};

// ==================== EKRAN DURUMU ====================
static struct {
    DisplayState currentState;
    // Home state
    char lastSender[DISP_SENDER_LEN];
    char lastMessage[DISP_MSG_LEN];
    int  rssi;
    int  pendingCount;
    bool emgActive;
    unsigned long emgStartTime;
    bool lastAckSuccess;
    char lastAckSender[DISP_SENDER_LEN];
    unsigned long lastAckTime;
    // Inbox state
    int inboxIndex;
    int inboxTotal;
    // Send category state
    int selectedCat;     // 0=SAGLIK, 1=YARDIM, 2=TEHLIKE
    // Send message state
    int selectedMsg;     // Kategori icindeki mesaj indeksi
    // Send animation
    bool sendingAnim;
    unsigned long sendAnimStart;
} ds; // display state

// ==================== EMG KATEGORİ TABLOSU ====================
static const char* const CAT_NAMES[] = { "SAGLIK", "YARDIM", "TEHLIKE" };
// Her kategorinin baslangic kodu ve mesaj sayisi
// SAGLIK: 1-5, YARDIM: 6-10, TEHLIKE: 11-15
static const uint8_t CAT_START[] = { 1, 6, 11 };
static const uint8_t CAT_SIZE[]  = { 5, 5, 5 };

// ==================== YARDIMCI: SINYAL ÇUBUKLARI ====================
static void drawSignalBars(int x, int y, int bars) {
    for (int i = 0; i < 4; i++) {
        int barHeight = 3 + (i * 3);
        int bx = x + (i * 4);
        int by = y - barHeight;
        if (i < bars) u8g2.drawBox(bx, by, 3, barHeight);
        else          u8g2.drawFrame(bx, by, 3, barHeight);
    }
}

// ==================== YARDIMCI: STATUS BAR (TÜM EKRANLAR) ====================
static void drawStatusBar() {
    char buf[32];
    u8g2.setFont(u8g2_font_5x7_tr);

    // Uptime saati (sol)
    unsigned long s = millis() / 1000;
    snprintf(buf, sizeof(buf), "%02lu:%02lu:%02lu", s/3600, (s%3600)/60, s%60);
    u8g2.drawStr(0, 8, buf);

    // Sinyal cubugu (sag)
    int bars = rssiToBars(ds.rssi);
    drawSignalBars(110, 10, bars);

    // Ayirici cizgi
    u8g2.drawHLine(0, 11, 128);
}

// ==================== BOOT EKRANI ====================
static void drawBootScreen() {
    char nodeName[32];
    snprintf(nodeName, sizeof(nodeName), "Node_%s", DEVICE_ID);

    u8g2.clearBuffer();
    u8g2.drawFrame(0, 0, 128, 64);
    u8g2.setFont(u8g2_font_helvB10_tr);
    int tw = u8g2.getStrWidth(nodeName);
    u8g2.drawStr((128 - tw) / 2, 16, nodeName);

    u8g2.setFont(u8g2_font_5x7_tr);
    u8g2.drawStr(8, 30, "LoRa Mesh Emergency");
    char ver[32];
    snprintf(ver, sizeof(ver), "v4 | ID:%s", DEVICE_ID);
    u8g2.drawStr(8, 42, ver);
    u8g2.drawStr(8, 54, "Baslatiliyor...");
    u8g2.drawHLine(4, 20, 120);
    u8g2.sendBuffer();
}

// ==================== DRAW: STATE_HOME ====================
static void drawHome() {
    char buf[48];
    u8g2.clearBuffer();
    drawStatusBar();

    // Ana govde (14-49px)
    if (ds.lastSender[0] != '\0') {
        u8g2.setFont(u8g2_font_5x8_tr);
        char* sep = strchr(ds.lastSender, '|');
        if (sep) {
            char np[16]="", up[32]="";
            int nl = sep - ds.lastSender;
            strncpy(np, ds.lastSender, nl); np[nl]='\0';
            strcpy(up, sep+1);
            snprintf(buf, sizeof(buf), "[%s|%s]", np, up);
        } else {
            snprintf(buf, sizeof(buf), "[Node:%s]", ds.lastSender);
        }
        if (u8g2.getStrWidth(buf) > 128) buf[25] = '\0';
        u8g2.drawStr(0, 23, buf);

        u8g2.setFont(u8g2_font_5x7_tr);
        int ml = strlen(ds.lastMessage);
        int cpl = 25;
        if (ml > 0) {
            char l1[26]; int n1 = (ml>cpl)?cpl:ml;
            memcpy(l1, ds.lastMessage, n1); l1[n1]='\0';
            u8g2.drawStr(0, 34, l1);
        }
        if (ml > cpl) {
            char l2[26]; int r = ml-cpl; int n2 = (r>cpl)?cpl:r;
            memcpy(l2, ds.lastMessage+cpl, n2); l2[n2]='\0';
            u8g2.drawStr(0, 44, l2);
        }
    } else {
        u8g2.setFont(u8g2_font_5x7_tr);
        u8g2.drawStr(10, 30, "Mesaj bekleniyor...");
        snprintf(buf, sizeof(buf), "Node_%s", DEVICE_ID);
        u8g2.drawStr(10, 42, buf);
    }

    // Alt bilgi cubugu (52-63px)
    u8g2.drawHLine(0, 50, 128);
    u8g2.setFont(u8g2_font_5x7_tr);

    if (ds.lastAckTime > 0 && (millis()-ds.lastAckTime) < 5000) {
        snprintf(buf, sizeof(buf), "%s:%s",
            ds.lastAckSuccess ? "ACK OK" : "ACK FAIL", ds.lastAckSender);
        u8g2.drawStr(0, 60, buf);
    } else if (ds.emgActive) {
        u8g2.drawStr(0, 60, "!! ACIL DURUM AKTIF !!");
    } else {
        // Navigation hint
        u8g2.drawStr(0, 60, "<INBOX");
        u8g2.drawStr(80, 60, "GONDER>");
    }

    u8g2.sendBuffer();
}

// ==================== DRAW: STATE_INBOX ====================
static void drawInbox() {
    char buf[48];
    u8g2.clearBuffer();
    drawStatusBar();

    u8g2.setFont(u8g2_font_5x8_tr);
    u8g2.drawStr(0, 22, "GELEN KUTUSU");
    u8g2.drawHLine(0, 24, 128);

    // Chat history'den mesaj goster
    xSemaphoreTake(xChatMutex, portMAX_DELAY);
    ds.inboxTotal = chatCount;

    if (chatCount == 0) {
        xSemaphoreGive(xChatMutex);
        u8g2.setFont(u8g2_font_5x7_tr);
        u8g2.drawStr(10, 40, "Mesaj yok.");
    } else {
        if (ds.inboxIndex >= chatCount) ds.inboxIndex = chatCount - 1;
        if (ds.inboxIndex < 0) ds.inboxIndex = 0;

        // En yeniden eskiye: chatCount-1 = en yeni
        int realIdx = (chatHead - chatCount + ds.inboxIndex + MAX_MESSAGES) % MAX_MESSAGES;
        Message m = chatHistory[realIdx]; // Kopyala (mutex altinda)
        xSemaphoreGive(xChatMutex);

        u8g2.setFont(u8g2_font_5x7_tr);
        snprintf(buf, sizeof(buf), "[%s] %d/%d", m.originNode, ds.inboxIndex+1, ds.inboxTotal);
        u8g2.drawStr(0, 34, buf);

        // Mesaj metni (2 satir)
        int tl = strlen(m.text);
        int cpl = 25;
        if (tl > 0) {
            char l1[26]; int n1=(tl>cpl)?cpl:tl;
            memcpy(l1, m.text, n1); l1[n1]='\0';
            u8g2.drawStr(0, 44, l1);
        }
        if (tl > cpl) {
            char l2[26]; int r=tl-cpl; int n2=(r>cpl)?cpl:r;
            memcpy(l2, m.text+cpl, n2); l2[n2]='\0';
            u8g2.drawStr(0, 54, l2);
        }
    }

    // Alt navigasyon
    u8g2.drawHLine(0, 56, 128);
    u8g2.setFont(u8g2_font_5x7_tr);
    u8g2.drawStr(0, 63, "<Onceki");
    u8g2.drawStr(78, 63, "Sonraki>");

    u8g2.sendBuffer();
}

// ==================== DRAW: STATE_SEND_CAT ====================
static void drawSendCat() {
    u8g2.clearBuffer();
    drawStatusBar();

    u8g2.setFont(u8g2_font_5x8_tr);
    u8g2.drawStr(0, 22, "KATEGORI SEC:");
    u8g2.drawHLine(0, 24, 128);

    // 3 kategori yatay gosterim
    u8g2.setFont(u8g2_font_5x7_tr);
    int totalW = 0;
    int widths[EMG_CAT_COUNT];
    for (int i = 0; i < EMG_CAT_COUNT; i++) {
        widths[i] = u8g2.getStrWidth(CAT_NAMES[i]);
        totalW += widths[i];
    }
    int spacing = (128 - totalW) / (EMG_CAT_COUNT + 1);
    int cx = spacing;

    for (int i = 0; i < EMG_CAT_COUNT; i++) {
        int y = 40;
        if (i == ds.selectedCat) {
            // XOR ile vurgulama kutusu
            u8g2.drawBox(cx - 2, y - 9, widths[i] + 4, 12);
            u8g2.setDrawColor(0);
            u8g2.drawStr(cx, y, CAT_NAMES[i]);
            u8g2.setDrawColor(1);
        } else {
            u8g2.drawStr(cx, y, CAT_NAMES[i]);
        }
        cx += widths[i] + spacing;
    }

    // Alt navigasyon
    u8g2.drawHLine(0, 50, 128);
    u8g2.setFont(u8g2_font_5x7_tr);
    u8g2.drawStr(0, 60, "<>:Sec  OK:Gir  X:Geri");

    u8g2.sendBuffer();
}

// ==================== DRAW: STATE_SEND_MSG ====================
static void drawSendMsg() {
    char buf[48];
    u8g2.clearBuffer();
    drawStatusBar();

    // Gonderim animasyonu aktifse
    if (ds.sendingAnim) {
        u8g2.setFont(u8g2_font_helvB10_tr);
        const char* t = "Gonderiliyor";
        int tw = u8g2.getStrWidth(t);
        u8g2.drawStr((128-tw)/2, 35, t);

        // Animasyon noktalari
        unsigned long elapsed = millis() - ds.sendAnimStart;
        int dots = (elapsed / 400) % 4;
        char dotBuf[5] = "";
        for (int i = 0; i < dots; i++) strcat(dotBuf, ".");
        u8g2.drawStr((128+tw)/2, 35, dotBuf);

        u8g2.setFont(u8g2_font_5x7_tr);
        u8g2.drawStr(30, 52, "LoRa Mesh TX...");
        u8g2.sendBuffer();
        return;
    }

    // Baslik: Kategori adi
    u8g2.setFont(u8g2_font_5x8_tr);
    snprintf(buf, sizeof(buf), "%s (%d/%d):", CAT_NAMES[ds.selectedCat],
             ds.selectedMsg + 1, CAT_SIZE[ds.selectedCat]);
    u8g2.drawStr(0, 22, buf);
    u8g2.drawHLine(0, 24, 128);

    // Mesaj kodu ve aciklamasi
    uint8_t code = CAT_START[ds.selectedCat] + ds.selectedMsg;
    const char* emgText = lookupEmgText(code);

    u8g2.setFont(u8g2_font_5x7_tr);
    snprintf(buf, sizeof(buf), "Kod: %d", code);
    u8g2.drawStr(0, 35, buf);

    // Mesaj metni (buyuk font)
    u8g2.setFont(u8g2_font_6x10_tr);
    int tw = u8g2.getStrWidth(emgText);
    u8g2.drawStr((128-tw)/2, 47, emgText);

    // Alt navigasyon
    u8g2.drawHLine(0, 50, 128);
    u8g2.setFont(u8g2_font_5x7_tr);
    u8g2.drawStr(0, 60, "<>:Sec OK:Gndr X:Geri");

    u8g2.sendBuffer();
}

// ==================== NON-BLOCKING DEBOUNCE ====================
static void updateButtons() {
    unsigned long now = millis();
    for (int i = 0; i < BTN_COUNT; i++) {
        bool reading = digitalRead(buttons[i].pin);
        buttons[i].pressed = false;

        if (reading != buttons[i].lastState) {
            buttons[i].lastDebounceTime = now;
        }
        if ((now - buttons[i].lastDebounceTime) >= BTN_DEBOUNCE_MS) {
            if (reading != buttons[i].currentState) {
                buttons[i].currentState = reading;
                // Active LOW: HIGH→LOW gecisi = basim
                if (buttons[i].currentState == LOW) {
                    buttons[i].pressed = true;
                }
            }
        }
        buttons[i].lastState = reading;
    }
}

// ==================== INPUT HANDLERS (DISPATCH TABLE) ====================

static void inputHome(Button b[]) {
    if (b[BTN_RIGHT].pressed) {
        ds.currentState = STATE_SEND_CAT;
        ds.selectedCat = 0;
    }
    if (b[BTN_LEFT].pressed) {
        ds.currentState = STATE_INBOX;
        // En yeni mesajdan basla
        xSemaphoreTake(xChatMutex, portMAX_DELAY);
        ds.inboxIndex = (chatCount > 0) ? chatCount - 1 : 0;
        xSemaphoreGive(xChatMutex);
    }
}

static void inputInbox(Button b[]) {
    if (b[BTN_RIGHT].pressed && ds.inboxIndex < ds.inboxTotal - 1) {
        ds.inboxIndex++;
    }
    if (b[BTN_LEFT].pressed && ds.inboxIndex > 0) {
        ds.inboxIndex--;
    }
    if (b[BTN_CANCEL].pressed) {
        ds.currentState = STATE_HOME;
    }
}

static void inputSendCat(Button b[]) {
    if (b[BTN_RIGHT].pressed) {
        ds.selectedCat = (ds.selectedCat + 1) % EMG_CAT_COUNT;
    }
    if (b[BTN_LEFT].pressed) {
        ds.selectedCat = (ds.selectedCat - 1 + EMG_CAT_COUNT) % EMG_CAT_COUNT;
    }
    if (b[BTN_OK].pressed) {
        ds.currentState = STATE_SEND_MSG;
        ds.selectedMsg = 0;
    }
    if (b[BTN_CANCEL].pressed) {
        ds.currentState = STATE_HOME;
    }
}

static void inputSendMsg(Button b[]) {
    // Animasyon sirasinda girdi kabul etme
    if (ds.sendingAnim) return;

    int maxMsg = CAT_SIZE[ds.selectedCat];
    if (b[BTN_RIGHT].pressed) {
        ds.selectedMsg = (ds.selectedMsg + 1) % maxMsg;
    }
    if (b[BTN_LEFT].pressed) {
        ds.selectedMsg = (ds.selectedMsg - 1 + maxMsg) % maxMsg;
    }
    if (b[BTN_OK].pressed) {
        // Mesaji gonder
        uint8_t code = CAT_START[ds.selectedCat] + ds.selectedMsg;
        sendLocalEmergency(code);
        // Gonderim animasyonu baslat
        ds.sendingAnim = true;
        ds.sendAnimStart = millis();
    }
    if (b[BTN_CANCEL].pressed) {
        ds.currentState = STATE_SEND_CAT;
    }
}

// ==================== DISPATCH TABLE'LAR ====================
static InputHandler inputHandlers[STATE_COUNT] = {
    inputHome, inputInbox, inputSendCat, inputSendMsg
};
static DrawHandler drawHandlers[STATE_COUNT] = {
    drawHome, drawInbox, drawSendCat, drawSendMsg
};

// ==================== EMG INVERT YÖNETİMİ ====================
static bool currentInvertState = false;
static void setDisplayInvert(bool invert) {
    if (invert != currentInvertState) {
        u8g2.sendF("c", invert ? 0xA7 : 0xA6);
        currentInvertState = invert;
    }
}

// ==================== FreeRTOS DISPLAY TASK ====================
static void vDisplayTask(void* pvParameters) {
    Serial.println("[DISPLAY] Task baslatildi (FSM)");
    DisplayEvent evt;

    while (true) {
        // 1) Queue'dan event (non-blocking, kisa timeout)
        if (xQueueReceive(xDisplayQueue, &evt, 0) == pdTRUE) {
            switch (evt.type) {
            case DISP_EVT_NORMAL_MSG:
                strncpy(ds.lastSender, evt.sender, DISP_SENDER_LEN-1);
                ds.lastSender[DISP_SENDER_LEN-1] = '\0';
                strncpy(ds.lastMessage, evt.message, DISP_MSG_LEN-1);
                ds.lastMessage[DISP_MSG_LEN-1] = '\0';
                ds.rssi = evt.rssi;
                break;
            case DISP_EVT_EMG_MSG:
                strncpy(ds.lastSender, evt.sender, DISP_SENDER_LEN-1);
                ds.lastSender[DISP_SENDER_LEN-1] = '\0';
                strncpy(ds.lastMessage, evt.message, DISP_MSG_LEN-1);
                ds.lastMessage[DISP_MSG_LEN-1] = '\0';
                ds.rssi = evt.rssi;
                ds.emgActive = true;
                ds.emgStartTime = millis();
                setDisplayInvert(true);
                // EMG geldiginde otomatik HOME'a don
                ds.currentState = STATE_HOME;
                break;
            case DISP_EVT_STATUS_UPDATE:
                ds.rssi = evt.rssi;
                ds.pendingCount = evt.pendingCount;
                break;
            case DISP_EVT_ACK_OK:
                ds.lastAckSuccess = true;
                strncpy(ds.lastAckSender, evt.sender, DISP_SENDER_LEN-1);
                ds.lastAckSender[DISP_SENDER_LEN-1] = '\0';
                ds.lastAckTime = millis();
                break;
            case DISP_EVT_ACK_FAIL:
                ds.lastAckSuccess = false;
                strncpy(ds.lastAckSender, evt.sender, DISP_SENDER_LEN-1);
                ds.lastAckSender[DISP_SENDER_LEN-1] = '\0';
                ds.lastAckTime = millis();
                break;
            case DISP_EVT_BOOT:
                break;
            }
        }

        // 2) EMG invert timeout
        if (ds.emgActive && (millis() - ds.emgStartTime) >= DISPLAY_EMG_INVERT_MS) {
            ds.emgActive = false;
            setDisplayInvert(false);
        }

        // 3) Gonderim animasyonu timeout
        if (ds.sendingAnim && (millis() - ds.sendAnimStart) >= DISPLAY_SEND_ANIM_MS) {
            ds.sendingAnim = false;
            ds.currentState = STATE_HOME;
        }

        // 4) Butonlari oku (non-blocking debounce)
        updateButtons();

        // 5) Dispatch table: input handler
        if (ds.currentState < STATE_COUNT) {
            inputHandlers[ds.currentState](buttons);
        }

        // 6) Dispatch table: draw handler
        if (ds.currentState < STATE_COUNT) {
            drawHandlers[ds.currentState]();
        }

        // 7) Task rahatlatma (20ms = ~50 FPS max)
        vTaskDelay(pdMS_TO_TICKS(DISPLAY_REFRESH_MS));
    }
}

// ==================== API FONKSİYONLARI ====================

void initDisplay() {
    xDisplayQueue = xQueueCreate(DISPLAY_QUEUE_SIZE, sizeof(DisplayEvent));
    if (!xDisplayQueue) {
        Serial.println("[DISPLAY] HATA: Queue olusturulamadi!");
        return;
    }
    memset(&ds, 0, sizeof(ds));
    ds.currentState = STATE_HOME;

    // Buton pinlerini yapilandir
    for (int i = 0; i < BTN_COUNT; i++) {
        pinMode(buttons[i].pin, INPUT_PULLUP);
    }

    // U8g2 baslat (Full Buffer)
    u8g2.setI2CAddress(OLED_I2C_ADDR * 2);
    u8g2.begin();
    u8g2.setContrast(200);

    drawBootScreen();
    delay(DISPLAY_BOOT_MS);

    Serial.println("[DISPLAY] U8g2 Full Buffer baslatildi");
    Serial.printf("[DISPLAY] Surucu: %s | Addr: 0x%02X | SDA:%d SCL:%d\n",
    #ifdef OLED_USE_SH1106
        "SH1106",
    #else
        "SSD1306",
    #endif
        OLED_I2C_ADDR, OLED_SDA_PIN, OLED_SCL_PIN);
    Serial.printf("[DISPLAY] Butonlar: L=%d R=%d OK=%d X=%d\n",
        BTN_LEFT_PIN, BTN_RIGHT_PIN, BTN_OK_PIN, BTN_CANCEL_PIN);
}

void startDisplayTask() {
    if (!xDisplayQueue) {
        Serial.println("[DISPLAY] HATA: Queue yok, task baslatilmiyor!");
        return;
    }
    BaseType_t r = xTaskCreate(vDisplayTask, "DisplayTask",
        DISPLAY_TASK_STACK, NULL, DISPLAY_TASK_PRIO, &displayTaskHandle);
    if (r == pdPASS)
        Serial.printf("[DISPLAY] FSM Task baslatildi (stack=%d, prio=%d)\n",
                      DISPLAY_TASK_STACK, DISPLAY_TASK_PRIO);
    else
        Serial.println("[DISPLAY] HATA: Task olusturulamadi!");
}

void displayNotifyMessage(const char* node, const char* user, const char* msg, int rssi, bool outgoing) {
    if (!xDisplayQueue) return;
    DisplayEvent evt;
    memset(&evt, 0, sizeof(evt));
    evt.type = DISP_EVT_NORMAL_MSG;
    evt.rssi = rssi;
    evt.isOutgoing = outgoing;
    if (node && user) snprintf(evt.sender, DISP_SENDER_LEN, "%s|%s", node, user);
    else if (node) { strncpy(evt.sender, node, DISP_SENDER_LEN-1); evt.sender[DISP_SENDER_LEN-1]='\0'; }
    if (msg) { strncpy(evt.message, msg, DISP_MSG_LEN-1); evt.message[DISP_MSG_LEN-1]='\0'; }
    xQueueSend(xDisplayQueue, &evt, 0);
}

void displayNotifyEmergency(const char* sender, uint8_t emgCode, int rssi, bool outgoing) {
    if (!xDisplayQueue) return;
    DisplayEvent evt;
    memset(&evt, 0, sizeof(evt));
    evt.type = DISP_EVT_EMG_MSG;
    evt.rssi = rssi;
    evt.emgCode = emgCode;
    evt.isOutgoing = outgoing;
    if (sender) { strncpy(evt.sender, sender, DISP_SENDER_LEN-1); evt.sender[DISP_SENDER_LEN-1]='\0'; }
    const char* emgText = lookupEmgText(emgCode);
    snprintf(evt.message, DISP_MSG_LEN, "[ACIL] %s", emgText);
    xQueueSend(xDisplayQueue, &evt, 0);
}

void displayNotifyStatus(int rssi, int pendingCount) {
    if (!xDisplayQueue) return;
    DisplayEvent evt;
    memset(&evt, 0, sizeof(evt));
    evt.type = DISP_EVT_STATUS_UPDATE;
    evt.rssi = rssi;
    evt.pendingCount = pendingCount;
    xQueueSend(xDisplayQueue, &evt, 0);
}

void displayNotifyAck(const char* sender, bool success) {
    if (!xDisplayQueue) return;
    DisplayEvent evt;
    memset(&evt, 0, sizeof(evt));
    evt.type = success ? DISP_EVT_ACK_OK : DISP_EVT_ACK_FAIL;
    if (sender) { strncpy(evt.sender, sender, DISP_SENDER_LEN-1); evt.sender[DISP_SENDER_LEN-1]='\0'; }
    xQueueSend(xDisplayQueue, &evt, 0);
}
