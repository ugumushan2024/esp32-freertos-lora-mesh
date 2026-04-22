#include <Arduino.h>
#include <WiFi.h>
#include "esp_sleep.h"
#include "driver/uart.h"

#include "config.h"
#include "lora_utils.h"
#include "chat_history.h"
#include "mesh_protocol.h"
#include "web_server.h"
#include "display_manager.h"

// ==================== CIHAZ AYARLARI ====================
const char* WIFI_SSID = "lora";
const char* WIFI_PASS = "1234567890";

// ==================== FreeRTOS GÖREVLER ====================

/**
 * GÖREV: LoRa UART RX + Paket Ayrıştırma (Core 0)
 *
 * MİMARİ DEĞİŞİKLİKLER (eski → yeni):
 *   - Serial2.read() byte-byte polling → ESP-IDF UART event queue
 *   - String += concatenation → PacketParser state machine (stack buffer)
 *   - millis() tabanlı checkPendingMessages() polling → KALDIRILDI
 *     (FreeRTOS Software Timer'lar bunu asenkron yönetiyor)
 *
 * Akış:
 *   1. xQueueReceive() ile UART event bekle (blocking, CPU israfı YOK)
 *   2. UART_DATA event'i geldiğinde uart_read_bytes() ile chunk oku
 *   3. Her byte'ı PacketParser state machine'e besle
 *   4. Geçerli paket tamamlandığında processLoRaPacket() otomatik çağrılır
 *   5. Periyodik olarak uyku modu kontrolü
 *
 * UART event tipleri:
 *   UART_DATA      → Yeni veri geldi
 *   UART_FIFO_OVF  → Donanım FIFO taştı (veri kaybı!)
 *   UART_BUFFER_FULL → Ring buffer taştı
 *   UART_FRAME_ERR → Framing hatası (baud rate uyumsuzluğu?)
 *   UART_PARITY_ERR → Parite hatası
 */
void loraRxTask(void* parameter) {
    Serial.println("[CORE 0] LoRa UART RX görevi başlatıldı");

    // Paket parser'ı başlat (stack'te yaşar, heap tahsisi yok)
    PacketParser parser;
    parserInit(&parser);

    // UART'dan okunan chunk buffer (stack'te)
    uint8_t rxChunk[128];

    // Uyku modu kontrol zamanı
    unsigned long lastSleepCheck = 0;

    // Ekran periyodik durum güncelleme zamanlayıcı
    unsigned long lastDisplayUpdate = 0;

    // UART event yapısı
    uart_event_t event;

    while (true) {
        // --- 1) UART Event Queue'dan olay bekle ---
        // pdMS_TO_TICKS(100): 100ms timeout ile bekle
        // Bu süre boyunca CPU bu göreve ayrılmaz — FreeRTOS diğer görevleri çalıştırır
        if (xQueueReceive(uartEventQueue, &event, pdMS_TO_TICKS(100))) {

            switch (event.type) {

            case UART_DATA:
            {
                // Veri geldi — chunk olarak oku (byte-byte değil!)
                // event.size = okunabilir byte sayısı
                int toRead = event.size;
                while (toRead > 0) {
                    int chunkSize = (toRead > (int)sizeof(rxChunk)) ? (int)sizeof(rxChunk) : toRead;
                    int bytesRead = uart_read_bytes(LORA_UART_NUM, rxChunk, chunkSize, pdMS_TO_TICKS(20));
                    if (bytesRead > 0) {
                        // Her byte'ı state machine'e besle
                        for (int i = 0; i < bytesRead; i++) {
                            parserFeedByte(&parser, rxChunk[i]);
                        }
                        toRead -= bytesRead;
                    } else {
                        break; // Okuma hatası veya timeout
                    }
                }
                break;
            }

            case UART_FIFO_OVF:
                // Donanım FIFO taştı — ciddi sorun, buffer'ı temizle
                Serial.println("[UART] UYARI: FIFO taşması! Buffer temizleniyor...");
                uart_flush_input(LORA_UART_NUM);
                xQueueReset(uartEventQueue);
                parserInit(&parser); // Parser'ı da sıfırla
                break;

            case UART_BUFFER_FULL:
                // Ring buffer taştı
                Serial.println("[UART] UYARI: Ring buffer dolu!");
                uart_flush_input(LORA_UART_NUM);
                xQueueReset(uartEventQueue);
                parserInit(&parser);
                break;

            case UART_FRAME_ERR:
                Serial.println("[UART] Frame hatası (baud rate kontrol edin)");
                break;

            case UART_PARITY_ERR:
                Serial.println("[UART] Parite hatası");
                break;

            default:
                break;
            }
        }

        // --- 2) Uyku modu yönetimi (her 60 saniyede bir kontrol) ---
        if (sleepModeEnabled && (millis() - lastSleepCheck > 60000)) {
            bool hasPending = false;
            xSemaphoreTake(xPendingMutex, portMAX_DELAY);
            for (int i = 0; i < PENDING_QUEUE_SIZE; i++) {
                if (pendingQueue[i].active) { hasPending = true; break; }
            }
            xSemaphoreGive(xPendingMutex);

            if (!hasPending) {
                Serial.printf("[SLEEP] Light sleep moduna giriliyor (%d sn)...\n",
                              (int)(SLEEP_DURATION_US / 1000000));
                Serial.flush();

                // LoRa modülünü uyku moduna al (M0=M1=HIGH)
                digitalWrite(M0_PIN, HIGH);
                digitalWrite(M1_PIN, HIGH);
                delay(50);

                esp_sleep_enable_timer_wakeup(SLEEP_DURATION_US);
                esp_sleep_enable_uart_wakeup(LORA_UART_NUM);
                esp_light_sleep_start();

                // Uyanış — LoRa modülünü normal moda döndür (M0=M1=LOW)
                digitalWrite(M0_PIN, LOW);
                digitalWrite(M1_PIN, LOW);
                delay(50);

                Serial.println("[SLEEP] Uyandı!");
            }
            lastSleepCheck = millis();
        }

        // --- 3) Ekran periyodik durum güncellemesi (her 2 saniyede bir) ---
        if (millis() - lastDisplayUpdate > 2000) {
            int currentRssi = estimateSignalQuality();
            int pCount = 0;
            xSemaphoreTake(xPendingMutex, portMAX_DELAY);
            for (int i = 0; i < PENDING_QUEUE_SIZE; i++) {
                if (pendingQueue[i].active) pCount++;
            }
            xSemaphoreGive(xPendingMutex);
            displayNotifyStatus(currentRssi, pCount);
            lastDisplayUpdate = millis();
        }
    }
}

/**
 * GÖREV: WiFi / Web Sunucu Yönetimi (Core 1)
 */
void webTask(void* parameter) {
    Serial.println("[CORE 1] WiFi/Web görevi başlatıldı");

    while (true) {
        dnsServer.processNextRequest();
        server.handleClient();
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

// ==================== SETUP ====================

void setup() {
    Serial.begin(115200);
    delay(100); // Seri port stabilizasyonu

    // --- GPIO Konfigürasyonu ---
    pinMode(M0_PIN, OUTPUT);
    pinMode(M1_PIN, OUTPUT);
    // AUX_PIN → initAuxInterrupt() tarafından ayarlanır

    digitalWrite(M0_PIN, LOW);  // Normal çalışma modu
    digitalWrite(M1_PIN, LOW);

    // --- ESP-IDF UART Sürücüsü (Arduino Serial2 yerine) ---
    // Bu noktadan sonra Serial2 objesi KULLANILMAZ
    initUartDriver();

    // --- AUX Pin Kesme Mimarisi ---
    // Blocking while(digitalRead) döngüsü yerine ISR tabanlı
    initAuxInterrupt();

    // --- FreeRTOS Mutex'leri ---
    xChatMutex    = xSemaphoreCreateMutex();
    xUartTxMutex  = xSemaphoreCreateMutex();
    xPendingMutex = xSemaphoreCreateMutex();
    xStatsMutex   = xSemaphoreCreateMutex();

    // --- PSRAM Chat Geçmişi (2000 mesajlık dairesel kuyruk) ---
    // Mutex'ler oluşturulduktan SONRA çağrılmalı
    initChatHistory();

    // --- PendingQueue Sıfırlama ---
    for (int i = 0; i < PENDING_QUEUE_SIZE; i++) {
        pendingQueue[i].active   = false;
        pendingQueue[i].ackTimer = NULL;
    }

    // --- I2C OLED Ekran Başlatma ---
    // U8g2 + FreeRTOS Queue + Boot ekranı (DISPLAY_BOOT_MS)
    initDisplay();

    // --- WiFi Access Point ---
    WiFi.mode(WIFI_AP);
    WiFi.softAP(WIFI_SSID, WIFI_PASS);

    // --- Captive Portal DNS ---
    dnsServer.start(53, "*", WiFi.softAPIP());

    // --- Web Sunucu Rotaları ---
    setupWebRoutes();

    // --- Sistem Bilgisi ---
    Serial.println();
    Serial.println("========================================================");
    Serial.println("  LoRa Mesh Chat v4 — Real-Time ISR + PSRAM Mimarisi");
    Serial.println("========================================================");
    Serial.printf( "  Cihaz ID   : %s\n", DEVICE_ID);
    Serial.printf( "  WiFi SSID  : %s\n", WIFI_SSID);
    Serial.print(  "  WiFi IP    : "); Serial.println(WiFi.softAPIP());
    Serial.printf( "  LoRa UART  : ESP-IDF UART%d (%d baud, RX=%d TX=%d)\n",
                   (int)LORA_UART_NUM, LORA_UART_BAUD, RX2_PIN, TX2_PIN);
    Serial.printf( "  AUX Pin    : GPIO%d (ISR CHANGE)\n", AUX_PIN);
    Serial.printf( "  M0/M1      : GPIO%d / GPIO%d\n", M0_PIN, M1_PIN);
    Serial.printf( "  Free SRAM  : %d bytes\n", (int)ESP.getFreeHeap());

    if (psramFound()) {
        Serial.printf( "  Free PSRAM : %d KB / %d KB\n",
                       (int)(ESP.getFreePsram() / 1024),
                       (int)(ESP.getPsramSize() / 1024));
    } else {
        Serial.println("  PSRAM      : Bulunamadı!");
    }

    Serial.println("  ─── Görev Dağılımı ───");
    Serial.println("  Core 0 : LoRa UART RX (event queue) + ISR + Sleep");
    Serial.println("  Core 1 : WiFi + Web + DNS + Stats");
    Serial.printf( "  Display: FreeRTOS Task (prio=%d, stack=%dB, FSM)\n", DISPLAY_TASK_PRIO, DISPLAY_TASK_STACK);
    Serial.printf( "  Buton   : L=%d R=%d OK=%d X=%d (debounce=%dms)\n",
                   BTN_LEFT_PIN, BTN_RIGHT_PIN, BTN_OK_PIN, BTN_CANCEL_PIN, BTN_DEBOUNCE_MS);
    Serial.println("  ─── ACK Mekanizması ───");
    Serial.printf( "  Timeout  : %dms | Max Retry: %d\n", ACK_TIMEOUT_MS, MAX_RETRIES);
    Serial.println("  Yöntem   : FreeRTOS Software Timer (polling YOK)");
    Serial.println("  ─── Chat Geçmişi ───");
    Serial.printf( "  Kapasite : %d mesaj (PSRAM dairesel kuyruk)\n", MAX_MESSAGES);
    Serial.printf( "  Bellek   : ~%d KB\n", (int)(MAX_MESSAGES * sizeof(Message) / 1024));
    Serial.println("  ─── Paket Doğrulama ───");
    Serial.println("  Yöntem   : State machine + separator count");
    Serial.printf( "  MESH v3  : %d separator (8 alan)\n", MESH_V3_SEP_COUNT);
    Serial.printf( "  MESH v2  : %d separator (6 alan)\n", MESH_V2_SEP_COUNT);
    Serial.printf( "  ACK      : %d separator (5 alan)\n", ACK_SEP_COUNT);
    Serial.println("========================================================");

    // --- FreeRTOS Görevleri ---
    // Display task: Düşük öncelik, core pinning yok
    startDisplayTask();

    // loraRxTask: Yüksek öncelik (2), Core 0'da
    // Stack: 12KB (UART event handling + parser buffer ihtiyacı)
    xTaskCreatePinnedToCore(
        loraRxTask, "LoRaRxTask", 12288, NULL, 2, &loraTaskHandle, 0
    );

    // webTask: Normal öncelik (1), Core 1'de
    xTaskCreatePinnedToCore(
        webTask, "WebTask", 8192, NULL, 1, &webTaskHandle, 1
    );
}

// ==================== LOOP ====================
// FreeRTOS görevleri kullanıldığı için loop() boş bırakılır.

void loop() {
    vTaskDelay(pdMS_TO_TICKS(1000));
}