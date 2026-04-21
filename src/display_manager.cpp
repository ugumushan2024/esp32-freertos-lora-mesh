#include "display_manager.h"
#include "mesh_protocol.h"
#include "lora_utils.h"
#include <U8g2lib.h>
#include <Wire.h>

// ==================== FreeRTOS HANDLE'LARI ====================
QueueHandle_t  xDisplayQueue    = NULL;
TaskHandle_t   displayTaskHandle = NULL;

// ==================== U8g2 DISPLAY INSTANCE ====================
//
// Page Buffer modu (_1_) kullanılır:
//   - Full frame buffer: 128×64/8 = 1024 byte RAM
//   - Page buffer: 128×8/8 = 128 byte RAM (8× tasarruf)
//   - Dezavantaj: firstPage()/nextPage() döngüsü gerekir
//   - ESP32-S3 için RAM kritik değil ama iyi pratik
//
// Constructor parametreleri:
//   U8G2_R0 = Rotasyon yok (0 derece)
//   U8X8_PIN_NONE = Reset pini kullanılmıyor (yazılımsal reset)
//   SCL, SDA = config.h'den alınan I2C pinleri
// ====================================================================

#ifdef OLED_USE_SH1106
    // SH1106 — 132x64 sürücü, 128x64 görünür alan (2px offset dahili)
    static U8G2_SH1106_128X64_NONAME_1_HW_I2C u8g2(
        U8G2_R0, U8X8_PIN_NONE, OLED_SCL_PIN, OLED_SDA_PIN);
#else
    // SSD1306 — 128x64 tam uyumlu
    static U8G2_SSD1306_128X64_NONAME_1_HW_I2C u8g2(
        U8G2_R0, U8X8_PIN_NONE, OLED_SCL_PIN, OLED_SDA_PIN);
#endif

// ==================== EKRAN DURUMU (SADECE TASK İÇİNDE ERİŞİLİR) ====================
//
// Bu değişkenler YALNIZCA vDisplayTask tarafından okunur/yazılır.
// Mutex gerekmez — tek consumer garantisi Queue tarafından sağlanır.
// ====================================================================

static struct {
    char lastSender[DISP_SENDER_LEN];   // Son mesajın göndericisi
    char lastMessage[DISP_MSG_LEN];     // Son mesaj içeriği
    int  rssi;                          // Güncel RSSI tahmini
    int  pendingCount;                  // Bekleyen mesaj sayısı
    bool emgActive;                     // EMG invert modu aktif mi
    unsigned long emgStartTime;         // EMG modunun başlangıç zamanı
    bool lastAckSuccess;                // Son ACK sonucu
    char lastAckSender[DISP_SENDER_LEN]; // Son ACK'ın ilgili göndericisi
    unsigned long lastAckTime;          // Son ACK zamanı (görsel feedback süresi)
} displayState;

// ==================== YARDIMCI: RSSI → SINYAL ÇUBUKLARI (ASCII) ====================
//
// 128x64 ekranda grafik çubuk çizmek yerine basit ASCII semboller:
//   ▂▄▆█  = 4 seviye (çok zayıf → çok güçlü)
//   rssiToBars() zaten lora_utils'te var, burada görsel karşılığı
// ====================================================================

static void drawSignalBars(int x, int y, int bars) {
    // Her çubuk: genişlik 3px, arası 1px, yükseklik artan
    for (int i = 0; i < 4; i++) {
        int barHeight = 3 + (i * 3);  // 3, 6, 9, 12 px
        int bx = x + (i * 4);
        int by = y - barHeight;
        if (i < bars) {
            u8g2.drawBox(bx, by, 3, barHeight);  // Dolu çubuk
        } else {
            u8g2.drawFrame(bx, by, 3, barHeight); // Boş çerçeve
        }
    }
}

// ==================== BOOT EKRANI ====================
//
// Cihaz açılışında gösterilen bilgi ekranı.
// Node ID otomatik olarak DEVICE_ID'den oluşturulur.
// ====================================================================

static void drawBootScreen() {
    char nodeName[32];
    snprintf(nodeName, sizeof(nodeName), "Node_%s", DEVICE_ID);

    u8g2.firstPage();
    do {
        // Çerçeve
        u8g2.drawFrame(0, 0, 128, 64);

        // Başlık
        u8g2.setFont(u8g2_font_helvB10_tr);
        int titleWidth = u8g2.getStrWidth(nodeName);
        u8g2.drawStr((128 - titleWidth) / 2, 16, nodeName);

        // Alt bilgiler (küçük font)
        u8g2.setFont(u8g2_font_5x7_tr);
        u8g2.drawStr(8, 30, "LoRa Mesh Emergency");

        char verLine[32];
        snprintf(verLine, sizeof(verLine), "v4 | ID:%s", DEVICE_ID);
        u8g2.drawStr(8, 42, verLine);

        u8g2.drawStr(8, 54, "Baslatiliyor...");

        // Dekoratif çizgi
        u8g2.drawHLine(4, 20, 120);
    } while (u8g2.nextPage());
}

// ==================== ANA UI ÇİZİM FONKSİYONU ====================
//
// Layout (128x64):
//   [0-12]   Status Bar: Node ID (truncated) | Sinyal çubukları (sağ)
//   [13]     Ayırıcı çizgi
//   [14-49]  Ana Gövde: [kimden | node] + mesaj (max 2 satır)
//   [50]     Ayırıcı çizgi
//   [51-63]  Alt bilgi: ACK durumu / Uptime saati
//
// Node ID uzun olsa bile sinyal çubukları sabit sağ köşededir.
// EMG modunda ekran hardware invert edilir (0xA7 komutu).
// ====================================================================

static void drawMainUI() {
    char buf[48];

    // Sinyal çubukları sabit sağ köşe: 4 çubuk × 4px = 16px
    // Sağdan 2px boşluk → çubuklar x=110'da başlar
    const int signalX = 110;

    u8g2.firstPage();
    do {
        // ---- STATUS BAR (üst 12px) ----
        u8g2.setFont(u8g2_font_5x7_tr);

        // Uptime saati: HH:MM:SS
        unsigned long uptimeSec = millis() / 1000;
        unsigned long hours   = uptimeSec / 3600;
        unsigned long minutes = (uptimeSec % 3600) / 60;
        unsigned long seconds = uptimeSec % 60;
        snprintf(buf, sizeof(buf), "%02lu:%02lu:%02lu", hours, minutes, seconds);
        
        int timeWidth = u8g2.getStrWidth(buf);
        u8g2.drawStr((128 - timeWidth) / 2, 8, buf);

        // Ayırıcı çizgi
        u8g2.drawHLine(0, 12, 128);

        // ---- ANA GÖVDE (14-49px) ----
        if (displayState.lastSender[0] != '\0') {
            // Gönderen: [Node | Kullanıcı] formatı
            u8g2.setFont(u8g2_font_5x8_tr);
            char nodePart[16] = "";
            char userPart[32] = "";
            char* sep = strchr(displayState.lastSender, '|');
            if (sep) {
                int nodeLen = sep - displayState.lastSender;
                strncpy(nodePart, displayState.lastSender, nodeLen);
                nodePart[nodeLen] = '\0';
                strcpy(userPart, sep + 1);
                snprintf(buf, sizeof(buf), "[Node:%s | %s]", nodePart, userPart);
            } else {
                snprintf(buf, sizeof(buf), "[Node:%s]", displayState.lastSender);
            }
            
            // Ekran genişliğine sığmazsa kırp
            if (u8g2.getStrWidth(buf) > 128) {
                int maxChars = 128 / 5;
                if (maxChars > 0 && maxChars < (int)sizeof(buf)) {
                    buf[maxChars] = '\0';
                }
            }
            u8g2.drawStr(0, 23, buf);

            // Mesaj içeriği — satır başına ~25 karakter (5px font, 128px genişlik)
            u8g2.setFont(u8g2_font_5x7_tr);

            int msgLen = strlen(displayState.lastMessage);
            int charsPerLine = 25;

            // Satır 1
            if (msgLen > 0) {
                char line1[26];
                int len1 = (msgLen > charsPerLine) ? charsPerLine : msgLen;
                memcpy(line1, displayState.lastMessage, len1);
                line1[len1] = '\0';
                u8g2.drawStr(0, 34, line1);
            }

            // Satır 2
            if (msgLen > charsPerLine) {
                char line2[26];
                int remaining = msgLen - charsPerLine;
                int len2 = (remaining > charsPerLine) ? charsPerLine : remaining;
                memcpy(line2, displayState.lastMessage + charsPerLine, len2);
                line2[len2] = '\0';
                u8g2.drawStr(0, 44, line2);
            }
        } else {
            // Henüz mesaj yok
            u8g2.setFont(u8g2_font_5x7_tr);
            u8g2.drawStr(16, 34, "Mesaj bekleniyor...");
        }

        // Ayırıcı çizgi
        u8g2.drawHLine(0, 50, 128);

        // ---- ALT BİLGİ ÇUBUĞU (52-63px) ----
        u8g2.setFont(u8g2_font_5x7_tr);

        // Son ACK durumu (kısa süre gösterilir, 5 saniye)
        if (displayState.lastAckTime > 0 &&
            (millis() - displayState.lastAckTime) < 5000) {
            if (displayState.lastAckSuccess) {
                snprintf(buf, sizeof(buf), "ACK OK: %s", displayState.lastAckSender);
            } else {
                snprintf(buf, sizeof(buf), "ACK FAIL: %s", displayState.lastAckSender);
            }
            u8g2.drawStr(0, 60, buf);
        } else {
            // EMG aktifse acil durum yazısı, değilse uptime saati
            if (displayState.emgActive) {
                u8g2.drawStr(0, 60, "!! ACIL DURUM AKTIF !!");
            } else {
                // Node ID (sol alt)
                snprintf(buf, sizeof(buf), "Node_%s", DEVICE_ID);
                int namePixelWidth = u8g2.getStrWidth(buf);
                if (namePixelWidth > (signalX - 2)) {
                    int maxChars = (signalX - 2) / 5;
                    if (maxChars > 0 && maxChars < (int)sizeof(buf)) {
                        buf[maxChars] = '\0';
                    }
                }
                u8g2.drawStr(0, 60, buf);

                // Sinyal çubukları (sağ alt)
                int bars = rssiToBars(displayState.rssi);
                drawSignalBars(signalX, 63, bars);
            }
        }

    } while (u8g2.nextPage());
}

// ==================== EMG INVERT YÖNETİMİ ====================
//
// SSD1306/SH1106 native display invert komutu:
//   0xA7 = Invert ON (tüm pikseller ters)
//   0xA6 = Invert OFF (normal)
//
// CPU maliyeti: SIFIR (donanım seviyesinde, piksel hesabı yok)
// Süre: DISPLAY_EMG_INVERT_MS sonra otomatik normal moda döner
// ====================================================================

static bool currentInvertState = false;

static void setDisplayInvert(bool invert) {
    if (invert != currentInvertState) {
        // U8g2 üzerinden SSD1306/SH1106 invert komutu
        // sendF: komut dizisi gönderir (c = command, e = end)
        if (invert) {
            u8g2.sendF("c", 0xA7);  // Display invert ON
        } else {
            u8g2.sendF("c", 0xA6);  // Display invert OFF
        }
        currentInvertState = invert;
    }
}

// ==================== FreeRTOS DISPLAY TASK ====================
//
// Düşük öncelikli (DISPLAY_TASK_PRIO = 0) bağımsız görev.
// Core pinning YOK — FreeRTOS scheduler boş core'u kullanır.
//
// Akış:
//   1. Queue'dan event bekle (blocking, DISPLAY_REFRESH_MS timeout)
//   2. Event varsa displayState'i güncelle
//   3. EMG timeout kontrolü
//   4. UI'ı yeniden çiz
//   5. Tekrar 1'e dön
//
// Queue boşsa timeout sonrası yine çizer → periyodik yenileme sağlar.
// ====================================================================

static void vDisplayTask(void* pvParameters) {
    Serial.println("[DISPLAY] Task baslatildi");

    DisplayEvent evt;
    unsigned long lastDrawTime = 0;
    bool needsRedraw = true;

    while (true) {
        // Queue'dan event bekle (timeout = DISPLAY_REFRESH_MS)
        BaseType_t received = xQueueReceive(
            xDisplayQueue, &evt, pdMS_TO_TICKS(DISPLAY_REFRESH_MS));

        if (received == pdTRUE) {
            // Event geldi — displayState'i güncelle
            switch (evt.type) {

            case DISP_EVT_NORMAL_MSG:
                strncpy(displayState.lastSender, evt.sender, DISP_SENDER_LEN - 1);
                displayState.lastSender[DISP_SENDER_LEN - 1] = '\0';
                strncpy(displayState.lastMessage, evt.message, DISP_MSG_LEN - 1);
                displayState.lastMessage[DISP_MSG_LEN - 1] = '\0';
                displayState.rssi = evt.rssi;
                needsRedraw = true;
                break;

            case DISP_EVT_EMG_MSG:
                strncpy(displayState.lastSender, evt.sender, DISP_SENDER_LEN - 1);
                displayState.lastSender[DISP_SENDER_LEN - 1] = '\0';
                strncpy(displayState.lastMessage, evt.message, DISP_MSG_LEN - 1);
                displayState.lastMessage[DISP_MSG_LEN - 1] = '\0';
                displayState.rssi = evt.rssi;
                displayState.emgActive = true;
                displayState.emgStartTime = millis();
                setDisplayInvert(true);
                needsRedraw = true;
                break;

            case DISP_EVT_STATUS_UPDATE:
                displayState.rssi = evt.rssi;
                displayState.pendingCount = evt.pendingCount;
                needsRedraw = true;
                break;

            case DISP_EVT_ACK_OK:
                displayState.lastAckSuccess = true;
                strncpy(displayState.lastAckSender, evt.sender, DISP_SENDER_LEN - 1);
                displayState.lastAckSender[DISP_SENDER_LEN - 1] = '\0';
                displayState.lastAckTime = millis();
                needsRedraw = true;
                break;

            case DISP_EVT_ACK_FAIL:
                displayState.lastAckSuccess = false;
                strncpy(displayState.lastAckSender, evt.sender, DISP_SENDER_LEN - 1);
                displayState.lastAckSender[DISP_SENDER_LEN - 1] = '\0';
                displayState.lastAckTime = millis();
                needsRedraw = true;
                break;

            case DISP_EVT_BOOT:
                // Boot ekranı zaten initDisplay()'de gösterildi
                needsRedraw = true;
                break;
            }
        }

        // EMG invert timeout kontrolü
        if (displayState.emgActive &&
            (millis() - displayState.emgStartTime) >= DISPLAY_EMG_INVERT_MS) {
            displayState.emgActive = false;
            setDisplayInvert(false);
            needsRedraw = true;
        }

        // Minimum yenileme aralığı koruması (I2C bus yükünü azalt)
        unsigned long now = millis();
        if (needsRedraw && (now - lastDrawTime) >= DISPLAY_REFRESH_MS) {
            drawMainUI();
            lastDrawTime = now;
            needsRedraw = false;
        }
    }
}

// ==================== API FONKSİYONLARI ====================
//
// Tüm displayNotify* fonksiyonları non-blocking'dir.
// xQueueSend timeout = 0 → Queue doluysa mesaj atılır.
// Bu, producer'ların (LoRa task, Timer callback) hiçbir zaman
// display I2C haberleşmesi yüzünden bloklanmamasını garanti eder.
// ====================================================================

void initDisplay() {
    // FreeRTOS Queue oluştur
    xDisplayQueue = xQueueCreate(DISPLAY_QUEUE_SIZE, sizeof(DisplayEvent));
    if (xDisplayQueue == NULL) {
        Serial.println("[DISPLAY] HATA: Queue olusturulamadi!");
        return;
    }

    // Display state sıfırla
    memset(&displayState, 0, sizeof(displayState));

    // U8g2 başlat
    u8g2.setI2CAddress(OLED_I2C_ADDR * 2); // U8g2 adresi 7-bit → 8-bit'e çevirir
    u8g2.begin();
    u8g2.setContrast(200); // Kontrast (0-255)

    // Boot ekranı göster
    drawBootScreen();
    delay(DISPLAY_BOOT_MS);

    Serial.println("[DISPLAY] U8g2 baslatildi");
    Serial.printf("[DISPLAY] Surucu: %s | Addr: 0x%02X | SDA:%d SCL:%d\n",
    #ifdef OLED_USE_SH1106
        "SH1106",
    #else
        "SSD1306",
    #endif
        OLED_I2C_ADDR, OLED_SDA_PIN, OLED_SCL_PIN);
}

void startDisplayTask() {
    if (xDisplayQueue == NULL) {
        Serial.println("[DISPLAY] HATA: Queue yok, task baslatilmiyor!");
        return;
    }

    // Core pinning yok — xTaskCreate (scheduler'a bırakılır)
    BaseType_t result = xTaskCreate(
        vDisplayTask,
        "DisplayTask",
        DISPLAY_TASK_STACK,
        NULL,
        DISPLAY_TASK_PRIO,
        &displayTaskHandle
    );

    if (result == pdPASS) {
        Serial.printf("[DISPLAY] Task baslatildi (stack=%d, prio=%d)\n",
                      DISPLAY_TASK_STACK, DISPLAY_TASK_PRIO);
    } else {
        Serial.println("[DISPLAY] HATA: Task olusturulamadi!");
    }
}

void displayNotifyMessage(const char* node, const char* user, const char* msg, int rssi, bool outgoing) {
    if (xDisplayQueue == NULL) return;

    DisplayEvent evt;
    memset(&evt, 0, sizeof(evt));
    evt.type = DISP_EVT_NORMAL_MSG;
    evt.rssi = rssi;
    evt.isOutgoing = outgoing;

    if (node && user) {
        snprintf(evt.sender, DISP_SENDER_LEN, "%s|%s", node, user);
    } else if (node) {
        strncpy(evt.sender, node, DISP_SENDER_LEN - 1);
        evt.sender[DISP_SENDER_LEN - 1] = '\0';
    }
    if (msg) {
        strncpy(evt.message, msg, DISP_MSG_LEN - 1);
        evt.message[DISP_MSG_LEN - 1] = '\0';
    }

    // Non-blocking gönder — Queue doluysa sessizce atılır
    xQueueSend(xDisplayQueue, &evt, 0);
}

void displayNotifyEmergency(const char* sender, uint8_t emgCode, int rssi, bool outgoing) {
    if (xDisplayQueue == NULL) return;

    DisplayEvent evt;
    memset(&evt, 0, sizeof(evt));
    evt.type = DISP_EVT_EMG_MSG;
    evt.rssi = rssi;
    evt.emgCode = emgCode;
    evt.isOutgoing = outgoing;

    if (sender) {
        strncpy(evt.sender, sender, DISP_SENDER_LEN - 1);
        evt.sender[DISP_SENDER_LEN - 1] = '\0';
    }

    // PROGMEM lookup — mesaj metnini struct'a kopyala
    const char* emgText = lookupEmgText(emgCode);
    snprintf(evt.message, DISP_MSG_LEN, "[ACIL] %s", emgText);

    // Non-blocking gönder
    xQueueSend(xDisplayQueue, &evt, 0);
}

void displayNotifyStatus(int rssi, int pendingCount) {
    if (xDisplayQueue == NULL) return;

    DisplayEvent evt;
    memset(&evt, 0, sizeof(evt));
    evt.type = DISP_EVT_STATUS_UPDATE;
    evt.rssi = rssi;
    evt.pendingCount = pendingCount;

    // Non-blocking gönder
    xQueueSend(xDisplayQueue, &evt, 0);
}

void displayNotifyAck(const char* sender, bool success) {
    if (xDisplayQueue == NULL) return;

    DisplayEvent evt;
    memset(&evt, 0, sizeof(evt));
    evt.type = success ? DISP_EVT_ACK_OK : DISP_EVT_ACK_FAIL;

    if (sender) {
        strncpy(evt.sender, sender, DISP_SENDER_LEN - 1);
        evt.sender[DISP_SENDER_LEN - 1] = '\0';
    }

    // Non-blocking gönder
    xQueueSend(xDisplayQueue, &evt, 0);
}
