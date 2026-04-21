#include "lora_utils.h"
#include "mesh_protocol.h"

// ==================== FreeRTOS SENKRONIZASYON ====================
SemaphoreHandle_t xChatMutex    = NULL;
SemaphoreHandle_t xUartTxMutex  = NULL;   // Eski adı: xSerialMutex
SemaphoreHandle_t xPendingMutex = NULL;
SemaphoreHandle_t xStatsMutex   = NULL;

// Task handle'ları
TaskHandle_t loraTaskHandle  = NULL;
TaskHandle_t webTaskHandle   = NULL;

// UART event queue
QueueHandle_t uartEventQueue = NULL;

// ==================== AUX PİN ISR DEĞİŞKENLERİ ====================
// volatile + DRAM_ATTR: ISR içinden güvenli erişim garantisi.
// DRAM_ATTR, değişkenlerin flash cache'den bağımsız DRAM'de kalmasını sağlar;
// aksi halde ISR sırasında flash cache-miss → guru meditation crash.

volatile unsigned long auxLastFallTime DRAM_ATTR = 0;
volatile unsigned long auxLastRiseTime DRAM_ATTR = 0;
volatile unsigned long auxLowDuration  DRAM_ATTR = 0;
volatile unsigned long auxSnapshotDuration DRAM_ATTR = 0;
volatile bool          auxSnapshotReady   DRAM_ATTR = false;

// ==================== AUX PİN ISR İMPLEMENTASYONU ====================
//
// IRAM_ATTR: ISR fonksiyonunun dahili RAM'de tutulmasını zorunlu kılar.
// Flash'tan çalışan kod ISR içinde kullanılırsa, SPI bus çakışması
// nedeniyle LoadProhibited exception oluşur.
//
// Mekanizma:
//   Falling edge (HIGH→LOW) : Modül meşgul, zaman damgası kaydedilir
//   Rising edge  (LOW→HIGH) : Modül hazır, LOW süresi hesaplanır,
//                              loraRxTask xTaskNotifyFromISR ile uyandırılır
// ====================================================================

void IRAM_ATTR auxISR() {
    // digitalRead yerine doğrudan GPIO register okuması
    // (digitalRead IRAM_ATTR değildir, flash'tan çağrılır → crash riski)
    bool pinHigh = (GPIO.in >> AUX_PIN) & 0x1;

    if (pinHigh) {
        // Rising edge — AUX HIGH oldu (modül hazır)
        auxLastRiseTime = micros();
        auxLowDuration  = auxLastRiseTime - auxLastFallTime;

        // Snapshot: paket işleme sırasında okunacak anlık değer
        auxSnapshotDuration = auxLowDuration;
        auxSnapshotReady    = true;

        // loraRxTask'ı uyandır (veri gelmiş olabilir)
        if (loraTaskHandle != NULL) {
            BaseType_t xHigherPriorityTaskWoken = pdFALSE;
            xTaskNotifyFromISR(loraTaskHandle, 0x01, eSetBits, &xHigherPriorityTaskWoken);
            portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
        }
    } else {
        // Falling edge — AUX LOW oldu (modül meşgul/veri alıyor)
        auxLastFallTime = micros();
    }
}

void initAuxInterrupt() {
    pinMode(AUX_PIN, INPUT);
    attachInterrupt(digitalPinToInterrupt(AUX_PIN), auxISR, CHANGE);
    Serial.println("[AUX] Kesme bağlandı (GPIO " + String(AUX_PIN) + ", CHANGE)");
}

// ==================== NON-BLOCKİNG SİNYAL KALİTESİ TAHMİNİ ====================
//
// ESKİ KOD: while(digitalRead(AUX_PIN) == LOW) döngüsü → 100ms blocking
// YENİ KOD: ISR'ın kaydettiği snapshot değerini okur → 0ms blocking
//
// Her rising edge'de auxSnapshotDuration kaydedilir ve auxSnapshotReady=true
// olur. estimateSignalQuality() bu snapshot'ı TÜKETİR (bir kez okunur),
// böylece her paket kendi ölçümünü alır.
//
// E220 modülünde AUX LOW süresi:
//   - Paketin hava süresini (airtime) yansıtır
//   - Kısa paketler daha kısa LOW süresi üretir
//   - Sinyal kalitesi ile DOLAYLI korelasyon vardır
//     (zayıf sinyal → daha fazla hata düzeltme → daha uzun LOW)
//
// Eşik değerleri E220-900T22D 9600baud için kalibre edilmiştir:
//   <10ms  → Çok güçlü (kısa paket, temiz sinyal)
//   10-30ms→ Güçlü
//   30-80ms→ Orta (tipik mesaj uzunluğu)
//   80-200ms→ Zayıf
//   >200ms → Çok zayıf (retry/bozulma olasılığı yüksek)
// ====================================================================

int estimateSignalQuality() {
    // Snapshot hazırsa tüket, yoksa son bilinen değeri kullan
    unsigned long duration;
    if (auxSnapshotReady) {
        duration = auxSnapshotDuration;
        auxSnapshotReady = false; // Tüketildi, sonraki paket için sıfırla
    } else {
        duration = auxLowDuration; // Fallback: son bilinen değer
    }

    // Süre 0 ise henüz ölçüm yapılmamış demektir
    if (duration == 0) return -70; // Varsayılan: orta

    if (duration < 10000)       return -30;   // Çok güçlü (<10ms)
    else if (duration < 30000)  return -50;   // Güçlü (10-30ms)
    else if (duration < 80000)  return -70;   // Orta (30-80ms)
    else if (duration < 200000) return -90;   // Zayıf (80-200ms)
    else                        return -110;  // Çok zayıf (>200ms)
}

int rssiToBars(int rssi) {
    if (rssi >= -40) return 5;
    if (rssi >= -60) return 4;
    if (rssi >= -75) return 3;
    if (rssi >= -90) return 2;
    return 1;
}

// ==================== ESP-IDF UART SÜRÜCÜSÜ ====================
//
// Arduino Serial2.begin() yerine ESP-IDF uart_driver_install() kullanılır.
// Avantajlar:
//   1. Event queue ile asenkron RX bildirimi (polling yerine)
//   2. Donanımsal FIFO + ring buffer yönetimi kernel seviyesinde
//   3. DMA benzeri veri transferi (CPU yükü minimalize)
//   4. UART hata olayları (FRAME_ERR, PARITY_ERR vb.) yakalanabilir
//
// DİKKAT: uart_driver_install() çağrıldıktan sonra Arduino Serial2
// objesi kullanılamaz! TX için uart_write_bytes() kullanılmalıdır.
// ====================================================================

void initUartDriver() {
    const uart_config_t uartConfig = {
        .baud_rate  = LORA_UART_BAUD,
        .data_bits  = UART_DATA_8_BITS,
        .parity     = UART_PARITY_DISABLE,
        .stop_bits  = UART_STOP_BITS_1,
        .flow_ctrl  = UART_HW_FLOWCTRL_DISABLE,
        .rx_flow_ctrl_thresh = 0,
        .source_clk = UART_SCLK_APB,
    };

    // UART parametrelerini konfigüre et
    ESP_ERROR_CHECK(uart_param_config(LORA_UART_NUM, &uartConfig));

    // Pin ataması (RX2_PIN → RX, TX2_PIN → TX, CTS/RTS kullanılmıyor)
    ESP_ERROR_CHECK(uart_set_pin(LORA_UART_NUM, TX2_PIN, RX2_PIN,
                                 UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));

    // UART sürücüsünü kur:
    //   RX buffer: LORA_UART_BUF_SIZE byte (dahili ring buffer)
    //   TX buffer: 0 (senkron yazma — uart_write_bytes bloklanır)
    //   Event queue: 20 olay kapasitesi
    ESP_ERROR_CHECK(uart_driver_install(LORA_UART_NUM, LORA_UART_BUF_SIZE,
                                         0, 20, &uartEventQueue, 0));

    Serial.println("[UART] ESP-IDF sürücüsü kuruldu (UART" +
                   String((int)LORA_UART_NUM) + ", " +
                   String(LORA_UART_BAUD) + " baud)");
}

void uartTransmit(const char* data, size_t len) {
    xSemaphoreTake(xUartTxMutex, portMAX_DELAY);
    uart_write_bytes(LORA_UART_NUM, data, len);
    xSemaphoreGive(xUartTxMutex);
}

// ==================== PAKET PARSER STATE MACHİNE ====================
//
// UART'dan gelen ham byte akışını geçerli mesh paketlerine dönüştürür.
//
// State Machine Akışı:
//   ┌──────────┐   byte >= 0x20   ┌─────────────┐
//   │ PKT_IDLE │ ───────────────► │PKT_RECEIVING │
//   └──────────┘                  └──────┬───────┘
//        ▲                               │
//        │    '\n' + validate()           │ byte biriktir
//        │    veya overflow/hata          │ '|' say
//        └───────────────────────────────-┘
//
// Doğrulama Kuralları (false framing koruması):
//   MESH v3 paketi → tam 7 adet '|' separator (8 alan)
//   MESH v2 paketi → tam 5 adet '|' separator (6 alan) — geriye uyumluluk
//   ACK paketi     → tam 4 adet '|' separator (5 alan)
//   Diğer          → atılır, seri monitöre loglanır
//
// Çöp Byte Toleransı:
//   Paket başındaki geçersiz byte'lar (LoRa modül preamble vb.)
//   otomatik olarak atlanır — MESH veya ACK prefix'i buffer içinde aranır.
// ====================================================================

void parserInit(PacketParser* p) {
    p->len            = 0;
    p->separatorCount = 0;
    p->state          = PKT_IDLE;
}

bool validatePacket(const char* buf, uint16_t len, uint8_t sepCount) {
    if (len < 3) return false; // Minimum: "ACK" = 3 karakter

    // --- MESH prefix kontrolü ---
    if (len >= 4 && strncmp(buf, MESH_PREFIX, 4) == 0) {
        // v3: MESH|originId|seq|ttl|hopCount|timestamp|user|msg → 7 separator
        if (sepCount == MESH_V3_SEP_COUNT) return true;
        // v2 geriye uyumluluk: MESH|originId|seq|ttl|user|msg → 5 separator
        if (sepCount == MESH_V2_SEP_COUNT) return true;
        return false;
    }

    // --- ACK prefix kontrolü ---
    if (len >= 3 && strncmp(buf, ACK_PREFIX, 3) == 0) {
        // ACK|originId|seq|ackFromId|ackTimestamp → 4 separator
        return (sepCount == ACK_SEP_COUNT);
    }

    // --- EMG prefix kontrolü ---
    if (len >= 3 && strncmp(buf, EMG_PREFIX, 3) == 0) {
        // EMG|originId|seq|ttl|hopCount|timestamp|code → 6 separator
        return (sepCount == EMG_SEP_COUNT);
    }

    return false; // Bilinmeyen prefix
}

void parserFeedByte(PacketParser* p, uint8_t byte) {
    switch (p->state) {

    case PKT_IDLE:
        // Geçerli yazdırılabilir karakter veya UTF-8 continuation byte bekle
        if (byte >= 0x20) {
            p->buf[0] = byte;
            p->len = 1;
            p->separatorCount = (byte == MESH_SEPARATOR) ? 1 : 0;
            p->state = PKT_RECEIVING;
        }
        // Kontrol karakterleri (0x00-0x1F) sessizce atlanır
        break;

    case PKT_RECEIVING:
        if (byte == '\n') {
            // ---- Paket sonu: doğrula ve işle ----
            p->buf[p->len] = '\0'; // Null-terminate

            // Çöp byte toleransı: buffer içinde MESH veya ACK prefix'ini ara
            const char* validStart = NULL;
            uint8_t adjustedSepCount = p->separatorCount;

            // Önce buffer başından kontrol et
            if ((p->len >= 4 && strncmp((char*)p->buf, MESH_PREFIX, 4) == 0) ||
                (p->len >= 3 && strncmp((char*)p->buf, ACK_PREFIX, 3) == 0)) {
                validStart = (const char*)p->buf;
            } else {
                // Prefix buffer başında değil — çöp byte'lar var
                // MESH veya ACK prefix'ini bul
                char* meshP = strstr((char*)p->buf, MESH_PREFIX);
                char* ackP  = strstr((char*)p->buf, ACK_PREFIX);
                char* emgP  = strstr((char*)p->buf, EMG_PREFIX);

                // MESH, ACK ve EMG arasından en erken olanı seç
                const char* candidates[3] = { meshP, ackP, emgP };
                for (int ci = 0; ci < 3; ci++) {
                    if (candidates[ci] && (!validStart || candidates[ci] < validStart)) {
                        validStart = candidates[ci];
                    }
                }

                if (validStart) {
                    // Atılan çöp byte'lardaki separator sayısını düşür
                    for (const char* c = (const char*)p->buf; c < validStart; c++) {
                        if (*c == MESH_SEPARATOR) adjustedSepCount--;
                    }
                    Serial.printf("[PARSER] %d çöp byte atıldı\n",
                                  (int)(validStart - (const char*)p->buf));
                }
            }

            if (validStart) {
                uint16_t validLen = p->len - (uint16_t)(validStart - (const char*)p->buf);
                if (validatePacket(validStart, validLen, adjustedSepCount)) {
                    // Geçerli paket — mesh protokolüne gönder
                    processLoRaPacket(validStart, validLen);
                } else {
                    Serial.printf("[PARSER] Geçersiz separator sayısı (%d): %s\n",
                                  adjustedSepCount, validStart);
                }
            }
            // Else: ne MESH ne ACK — sessizce at

            // Parser'ı sıfırla
            p->len = 0;
            p->separatorCount = 0;
            p->state = PKT_IDLE;

        } else if (byte == '\r') {
            // CR karakteri atla (Windows satır sonu uyumluluğu)

        } else if (byte >= 0x20) {
            // Geçerli byte — tampona ekle
            if (p->len < MAX_PACKET_SIZE - 1) {
                if (byte == MESH_SEPARATOR) p->separatorCount++;
                p->buf[p->len++] = byte;
            } else {
                // Tampon taşması — paketi at, sıfırla
                Serial.println("[PARSER] Tampon taştı, paket atılıyor");
                p->len = 0;
                p->separatorCount = 0;
                p->state = PKT_IDLE;
            }
        }
        // byte < 0x20 && byte != '\n' && byte != '\r' → kontrol karakteri, atla
        break;
    }
}

// ==================== YARDIMCI FONKSİYONLAR ====================

String formatUptime(unsigned long ms) {
    unsigned long secs  = ms / 1000;
    unsigned long mins  = secs / 60;
    unsigned long hours = mins / 60;
    unsigned long days  = hours / 24;

    if (days > 0)  return String(days) + "g " + String(hours % 24) + "s " + String(mins % 60) + "dk";
    if (hours > 0) return String(hours) + "s " + String(mins % 60) + "dk " + String(secs % 60) + "sn";
    if (mins > 0)  return String(mins) + "dk " + String(secs % 60) + "sn";
    return String(secs) + "sn";
}
