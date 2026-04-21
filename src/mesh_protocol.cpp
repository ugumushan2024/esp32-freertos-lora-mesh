#include "mesh_protocol.h"
#include "chat_history.h"
#include "lora_utils.h"
#include "display_manager.h"

// ==================== GLOBAL DEĞİŞKENLER ====================

// Dedup dairesel tampon
String seenMessages[DEDUP_CACHE_SIZE];
int seenIndex = 0;

// Bekleyen mesaj kuyruğu
PendingMessage pendingQueue[PENDING_QUEUE_SIZE];

// Bu cihazın mesaj sayacı (dedup kimliği için)
unsigned long msgSequence = 0;

// İstatistikler
volatile unsigned long totalTxCount     = 0;
volatile unsigned long totalRxCount     = 0;
volatile unsigned long totalAckOk       = 0;
volatile unsigned long totalAckFail     = 0;
volatile unsigned long totalRetryCount  = 0;
volatile unsigned long totalRelayCount  = 0;
volatile unsigned long lastRxTimestamp  = 0;

// Uyku modu
volatile bool sleepModeEnabled = false;
volatile bool deviceAwake      = true;

// ==================== DEDUP FONKSİYONLARI ====================

bool isMessageSeen(const String& msgId) {
    for (int i = 0; i < DEDUP_CACHE_SIZE; i++) {
        if (seenMessages[i] == msgId) return true;
    }
    return false;
}

void markMessageSeen(const String& msgId) {
    seenMessages[seenIndex] = msgId;
    seenIndex = (seenIndex + 1) % DEDUP_CACHE_SIZE;
}

// ==================== PAKET GÖNDERİM FONKSİYONLARI ====================
//
// String concatenation yerine snprintf ile stack buffer kullanılır.
// TX: uartTransmit() → uart_write_bytes() + xUartTxMutex
// ====================================================================

int sendLoRaPacket(const String& originId, unsigned long seq, int ttl, int hopCount,
                    unsigned long timestamp, const String& user, const String& msg) {
    // Stack'te paket oluştur — heap tahsisi YOK
    char pkt[MAX_PACKET_SIZE];
    int pktSize = snprintf(pkt, sizeof(pkt), "%s%c%s%c%lu%c%d%c%d%c%lu%c%s%c%s\n",
        MESH_PREFIX, MESH_SEPARATOR,
        originId.c_str(), MESH_SEPARATOR,
        seq, MESH_SEPARATOR,
        ttl, MESH_SEPARATOR,
        hopCount, MESH_SEPARATOR,
        timestamp, MESH_SEPARATOR,
        user.c_str(), MESH_SEPARATOR,
        msg.c_str());

    if (pktSize <= 0 || pktSize >= (int)sizeof(pkt)) {
        Serial.println("[LoRa TX] HATA: Paket boyutu geçersiz!");
        return 0;
    }

    // Thread-safe UART TX
    uartTransmit(pkt, pktSize);

    xSemaphoreTake(xStatsMutex, portMAX_DELAY);
    totalTxCount++;
    xSemaphoreGive(xStatsMutex);

    Serial.printf("[LoRa TX] (%dB) %s", pktSize, pkt);
    return pktSize;
}

void sendACK(const String& originId, unsigned long seq) {
    char pkt[128];
    int pktSize = snprintf(pkt, sizeof(pkt), "%s%c%s%c%lu%c%s%c%lu\n",
        ACK_PREFIX, MESH_SEPARATOR,
        originId.c_str(), MESH_SEPARATOR,
        seq, MESH_SEPARATOR,
        DEVICE_ID, MESH_SEPARATOR,
        millis());

    if (pktSize > 0 && pktSize < (int)sizeof(pkt)) {
        uartTransmit(pkt, pktSize);
        Serial.printf("[LoRa ACK TX] %s", pkt);
    }
}

// ==================== FreeRTOS SOFTWARE TIMER — ACK YÖNETİMİ ====================
//
// ESKİ MİMARİ:
//   checkPendingMessages() fonksiyonu loraTask içinde her 500ms'de
//   millis() ile polling yapıyordu → CPU israfı, gecikme.
//
// YENİ MİMARİ:
//   Her gönderilen mesaj için bağımsız xTimerCreate() ile one-shot timer.
//   Timer, ACK_TIMEOUT_MS sonra ackTimeoutCallback'i tetikler.
//   ACK alınırsa timer xTimerStop() + xTimerDelete() ile iptal edilir.
//
// Avantajlar:
//   - Sıfır CPU israfı (polling yok)
//   - Her mesaj bağımsız timeout'a sahip (hassas zamanlama)
//   - FreeRTOS daemon task'ı üzerinden çalışır (ayrı task gerekmez)
//
// Timer ID = pending queue slot indeksi (void* cast)
// ====================================================================

void ackTimeoutCallback(TimerHandle_t xTimer) {
    int slotIdx = (int)(uintptr_t)pvTimerGetTimerID(xTimer);

    // Slot sınır kontrolü
    if (slotIdx < 0 || slotIdx >= PENDING_QUEUE_SIZE) {
        xTimerDelete(xTimer, 0);
        return;
    }

    xSemaphoreTake(xPendingMutex, portMAX_DELAY);

    if (!pendingQueue[slotIdx].active) {
        // Slot zaten iptal edilmiş (ACK alınmış olabilir)
        xSemaphoreGive(xPendingMutex);
        xTimerDelete(xTimer, 0);
        return;
    }

    if (pendingQueue[slotIdx].retryCount >= MAX_RETRIES) {
        // ---- BAŞARISIZ: Maksimum yeniden gönderim aşıldı ----
        uint32_t msgId  = pendingQueue[slotIdx].messageId;
        int retries     = pendingQueue[slotIdx].retryCount;
        String debugId  = pendingQueue[slotIdx].originId + ":" + String(pendingQueue[slotIdx].seq);

        pendingQueue[slotIdx].active   = false;
        pendingQueue[slotIdx].ackTimer = NULL;
        xSemaphoreGive(xPendingMutex);

        // Chat geçmişinde durumu güncelle: 2 = başarısız
        updateMessageStatus(msgId, 2);
        updateMessageMeta(msgId, 0, retries);

        xSemaphoreTake(xStatsMutex, portMAX_DELAY);
        totalAckFail++;
        xSemaphoreGive(xStatsMutex);

        Serial.println("[TIMER] BAŞARISIZ (max retry): " + debugId);

        // Ekrana ACK FAIL bildirimi
        displayNotifyAck(debugId.c_str(), false);

        // Timer'ı sil (one-shot, tekrar kullanılmayacak)
        xTimerDelete(xTimer, 0);

    } else {
        // ---- YENİDEN GÖNDER: Retry sayacını artır ----
        pendingQueue[slotIdx].retryCount++;

        // Slot verilerini kopyala (mutex altında)
        String oId          = pendingQueue[slotIdx].originId;
        unsigned long sq    = pendingQueue[slotIdx].seq;
        int t               = pendingQueue[slotIdx].ttl;
        String usr          = pendingQueue[slotIdx].user;
        String ms           = pendingQueue[slotIdx].msg;
        int retry           = pendingQueue[slotIdx].retryCount;

        xSemaphoreGive(xPendingMutex);

        xSemaphoreTake(xStatsMutex, portMAX_DELAY);
        totalRetryCount++;
        xSemaphoreGive(xStatsMutex);

        Serial.printf("[TIMER] Retry %d/%d → %s:%lu\n", retry, MAX_RETRIES, oId.c_str(), sq);

        // Paketi yeniden gönder
        sendLoRaPacket(oId, sq, t, 0, millis(), usr, ms);

        // Timer'ı yeniden başlat (sonraki timeout için)
        xTimerReset(xTimer, 0);
    }
}

void addToPendingQueue(const String& originId, unsigned long seq, int ttl,
                       const String& user, const String& msg, uint32_t msgId, int pktSize) {
    xSemaphoreTake(xPendingMutex, portMAX_DELAY);

    for (int i = 0; i < PENDING_QUEUE_SIZE; i++) {
        if (!pendingQueue[i].active) {
            pendingQueue[i].active      = true;
            pendingQueue[i].originId    = originId;
            pendingQueue[i].seq         = seq;
            pendingQueue[i].ttl         = ttl;
            pendingQueue[i].user        = user;
            pendingQueue[i].msg         = msg;
            pendingQueue[i].sentTime    = millis();
            pendingQueue[i].retryCount  = 1;
            pendingQueue[i].messageId   = msgId;
            pendingQueue[i].packetSize  = pktSize;

            // FreeRTOS Software Timer oluştur (one-shot)
            // Timer ID = slot indeksi → callback'te hangi mesaj olduğunu biliriz
            pendingQueue[i].ackTimer = xTimerCreate(
                "ACK",                              // Timer adı (debug için)
                pdMS_TO_TICKS(ACK_TIMEOUT_MS),      // Periyot
                pdFALSE,                            // One-shot (otomatik tekrar YOK)
                (void*)(uintptr_t)i,                // Timer ID = slot indeksi
                ackTimeoutCallback                  // Callback fonksiyonu
            );

            if (pendingQueue[i].ackTimer) {
                xTimerStart(pendingQueue[i].ackTimer, 0);
            } else {
                Serial.println("[TIMER] HATA: xTimerCreate başarısız!");
            }

            break;
        }
    }

    xSemaphoreGive(xPendingMutex);
}

void sendLocalMessage(const String& user, const String& msg) {
    unsigned long seq = msgSequence++;
    String msgId = String(DEVICE_ID) + ":" + String(seq);
    markMessageSeen(msgId);

    unsigned long ts = millis();

    // LoRa ile gönder (hopCount=0, kendi mesajımız)
    int pktSize = sendLoRaPacket(DEVICE_ID, seq, MESH_DEFAULT_TTL, 0, ts, user, msg);

    // Yerel geçmişe ekle (durum: 0 = gönderiliyor)
    uint32_t histId = addMessageToHistory(user, msg, false, 0,
        String(DEVICE_ID), seq, ts, 0, 0, pktSize);

    // Bekleyen kuyruğa ekle — Software Timer otomatik başlar
    addToPendingQueue(DEVICE_ID, seq, MESH_DEFAULT_TTL, user, msg, histId, pktSize);

    // Ekrana yerel mesaj bildirimi
    displayNotifyMessage(DEVICE_ID, user.c_str(), msg.c_str(), 0, true);
}

// ==================== PAKET İŞLEME FONKSİYONLARI ====================
//
// processLoRaPacket() artık const char* + len alır (String& yerine).
// State machine tarafından doğrulandıktan sonra çağrılır.
// Separator sayısı zaten doğrulanmış durumda — burada tekrar sayılmaz.
//
// processACKPacket() da const char* + len alır.
// ACK alındığında ilgili Software Timer durdurulur ve silinir.
// ====================================================================

void processACKPacket(const char* raw, uint16_t len) {
    // Alanları ayıkla: ACK|originId|seq|ackFromId|ackTimestamp
    // Separator sayısı state machine tarafından 4 olarak doğrulandı
    char buf[128];
    uint16_t copyLen = (len < sizeof(buf) - 1) ? len : sizeof(buf) - 1;
    memcpy(buf, raw, copyLen);
    buf[copyLen] = '\0';

    // Trim
    char* p = buf;
    while (*p == ' ' || *p == '\t') p++;
    char* end = p + strlen(p) - 1;
    while (end > p && (*end == ' ' || *end == '\t' || *end == '\n' || *end == '\r')) *end-- = '\0';

    // Alanları ayır
    char* fields[5] = {NULL};
    int fieldCount = 0;
    char* token = p;

    for (int i = 0; i < 5 && token; i++) {
        fields[i] = token;
        fieldCount++;
        if (i < 4) {
            char* sep = strchr(token, MESH_SEPARATOR);
            if (sep) {
                *sep = '\0';
                token = sep + 1;
            } else {
                token = NULL;
            }
        }
    }

    if (fieldCount < 4 || strcmp(fields[0], ACK_PREFIX) != 0) return;

    String originId = String(fields[1]);
    unsigned long seq = strtoul(fields[2], NULL, 10);
    String ackFrom = String(fields[3]);

    // Bu ACK bize mi ait?
    if (originId == String(DEVICE_ID)) {
        String debugMsgId = originId + ":" + String(seq);
        Serial.println("[ACK RX] Mesaj onaylandı: " + debugMsgId + " (" + ackFrom + " tarafından)");

        xSemaphoreTake(xPendingMutex, portMAX_DELAY);
        for (int i = 0; i < PENDING_QUEUE_SIZE; i++) {
            if (pendingQueue[i].active &&
                pendingQueue[i].originId == originId &&
                pendingQueue[i].seq == seq) {

                uint32_t msgId = pendingQueue[i].messageId;
                unsigned long rtt = millis() - pendingQueue[i].sentTime;
                int retries = pendingQueue[i].retryCount;

                // Software Timer'ı durdur ve sil
                if (pendingQueue[i].ackTimer) {
                    xTimerStop(pendingQueue[i].ackTimer, 0);
                    xTimerDelete(pendingQueue[i].ackTimer, 0);
                    pendingQueue[i].ackTimer = NULL;
                }
                pendingQueue[i].active = false;

                xSemaphoreGive(xPendingMutex);

                // Durum güncelle: 1 = iletildi
                updateMessageStatus(msgId, 1);
                updateMessageMeta(msgId, rtt, retries);

                xSemaphoreTake(xStatsMutex, portMAX_DELAY);
                totalAckOk++;
                xSemaphoreGive(xStatsMutex);

                Serial.printf("[ACK RX] RTT=%lums, Retries=%d\n", rtt, retries);

                // Ekrana ACK OK bildirimi
                displayNotifyAck(debugMsgId.c_str(), true);

                return;
            }
        }
        xSemaphoreGive(xPendingMutex);
    }
}

void processLoRaPacket(const char* raw, uint16_t len) {
    if (len == 0) return;

    // Çalışma buffer'ı — stack'te, heap tahsisi yok
    char buf[MAX_PACKET_SIZE];
    uint16_t copyLen = (len < sizeof(buf) - 1) ? len : sizeof(buf) - 1;
    memcpy(buf, raw, copyLen);
    buf[copyLen] = '\0';

    // Trim
    char* p = buf;
    while (*p == ' ' || *p == '\t') p++;
    char* end = p + strlen(p) - 1;
    while (end > p && (*end == ' ' || *end == '\t' || *end == '\n' || *end == '\r')) *end-- = '\0';
    uint16_t trimmedLen = strlen(p);
    if (trimmedLen == 0) return;

    // --- ACK paketi mi? ---
    if (strncmp(p, ACK_PREFIX, 3) == 0) {
        processACKPacket(p, trimmedLen);
        return;
    }

    // --- EMG paketi mi? ---
    if (strncmp(p, EMG_PREFIX, 3) == 0) {
        processEmgPacket(p, trimmedLen);
        return;
    }

    // --- MESH paketi ayrıştırma ---
    // Alanları null-terminate ederek ayır
    char* fields[8] = {NULL};
    int fieldCount = 0;
    char* token = p;

    for (int i = 0; i < 8 && token; i++) {
        fields[i] = token;
        fieldCount++;
        if (i < 7) {
            char* sep = strchr(token, MESH_SEPARATOR);
            if (sep) {
                *sep = '\0';
                token = sep + 1;
            } else {
                token = NULL;
            }
        }
    }

    // v3 format (8 alan): MESH|originId|seq|ttl|hopCount|timestamp|user|msg
    if (fieldCount == 8 && strcmp(fields[0], MESH_PREFIX) == 0) {
        String originId     = String(fields[1]);
        unsigned long seq   = strtoul(fields[2], NULL, 10);
        int ttl             = atoi(fields[3]);
        int hopCount        = atoi(fields[4]);
        unsigned long remoteTs = strtoul(fields[5], NULL, 10);
        String user         = String(fields[6]);
        String msg          = String(fields[7]);

        // Dedup kontrolü
        String msgIdStr = originId + ":" + String(seq);
        if (isMessageSeen(msgIdStr)) {
            Serial.println("[LoRa RX] Tekrar mesaj atlandı: " + msgIdStr);
            return;
        }
        markMessageSeen(msgIdStr);

        // Kendi mesajımız mı?
        if (originId == DEVICE_ID) {
            Serial.println("[LoRa RX] Kendi mesajımız geri geldi, atlanıyor: " + msgIdStr);
            return;
        }

        // ISR tabanlı non-blocking sinyal kalitesi
        int rssi = estimateSignalQuality();

        xSemaphoreTake(xStatsMutex, portMAX_DELAY);
        totalRxCount++;
        lastRxTimestamp = millis();
        xSemaphoreGive(xStatsMutex);

        int pktSize = len;

        Serial.printf("[LoRa RX] Node=%s Seq=%lu Hops=%d RSSI≈%ddBm %s: %s (%dB)\n",
            originId.c_str(), seq, hopCount, rssi, user.c_str(), msg.c_str(), pktSize);

        // Chat geçmişine ekle
        addMessageToHistory(user, msg, true, 3,
            originId, seq, remoteTs, hopCount, rssi, pktSize);

        // ACK gönder
        sendACK(originId, seq);

        // Ekrana gelen mesaj bildirimi
        displayNotifyMessage(originId.c_str(), user.c_str(), msg.c_str(), rssi, false);

        // Mesh Relay
        if (ttl > 1) {
            sendLoRaPacket(originId, seq, ttl - 1, hopCount + 1, remoteTs, user, msg);
            xSemaphoreTake(xStatsMutex, portMAX_DELAY);
            totalRelayCount++;
            xSemaphoreGive(xStatsMutex);
            Serial.printf("[LoRa RELAY] TTL=%d Hops=%d\n", ttl - 1, hopCount + 1);
        }
        return;
    }

    // v2 format (6 alan): MESH|originId|seq|ttl|user|msg — geriye uyumluluk
    if (fieldCount >= 6 && strcmp(fields[0], MESH_PREFIX) == 0) {
        String originId     = String(fields[1]);
        unsigned long seq   = strtoul(fields[2], NULL, 10);
        int ttl             = atoi(fields[3]);
        String user         = String(fields[4]);
        String msg          = String(fields[5]);

        String msgIdStr = originId + ":" + String(seq);
        if (isMessageSeen(msgIdStr)) return;
        markMessageSeen(msgIdStr);
        if (originId == DEVICE_ID) return;

        int rssi = estimateSignalQuality();

        xSemaphoreTake(xStatsMutex, portMAX_DELAY);
        totalRxCount++;
        lastRxTimestamp = millis();
        xSemaphoreGive(xStatsMutex);

        addMessageToHistory(user, msg, true, 3,
            originId, seq, millis(), MESH_DEFAULT_TTL - ttl, rssi, len);

        sendACK(originId, seq);

        if (ttl > 1) {
            sendLoRaPacket(originId, seq, ttl - 1, MESH_DEFAULT_TTL - ttl + 1, millis(), user, msg);
            xSemaphoreTake(xStatsMutex, portMAX_DELAY);
            totalRelayCount++;
            xSemaphoreGive(xStatsMutex);
        }
        return;
    }

    // Geçersiz paket — state machine bunu genelde yakalar,
    // ama savunma amaçlı burada da loglanır
    Serial.printf("[LoRa RX] İşlenemeyen paket (%d alan): %s\n", fieldCount, raw);
}

// ==================== ACİL DURUM (EMG) MODÜLÜ ====================
//
// PROGMEM Lookup Table:
//   Flash memory'de tutulan sabit dizi. Heap tahsisi YOK.
//   pgm_read_byte() ile PROGMEM'den güvenli okuma yapılır.
//
// Paket Formatı:
//   EMG|originId|seq|ttl|hopCount|timestamp|code\n
//   (~25-30 byte — MESH paketinin ~1/3'ü)
//
// Chat geçmişine ekleme:
//   user = "[ACİL]", text = lookupEmgText(code)
//   Böylece mevcut web arayüzü EMG mesajlarını normal mesaj gibi gösterir.
// ====================================================================

static const EmgEntry EMG_TABLE[] PROGMEM = {
    {  1, "Doktor Lazim"          },
    {  2, "Ilk Yardim Gerekli"    },
    {  3, "Ambulans Cagin"        },
    {  4, "Yarali Var"            },
    {  5, "Enkaz Altindayim"      },
    {  6, "Konumumu Paylasiyorum" },
    {  7, "Guvendeyim"            },
    {  8, "Buraya Gelin"          },
    {  9, "Yiyecek/Su Lazim"      },
    { 10, "Barinma Lazim"         },
    { 11, "Yangin Var"            },
    { 12, "Yol Kapali"            },
    { 13, "Elektrik Yok"          },
    { 14, "Cocuk/Yasli Kayip"     },
    { 15, "Tehlike - Uzak Durun"  },
};

// Fallback buffer — bilinmeyen kodlar için statik (thread-safe değil ama kısa ömürlü)
static char emgFallbackBuf[24];

const char* lookupEmgText(uint8_t code) {
    for (int i = 0; i < EMG_CODE_COUNT; i++) {
        uint8_t tableCode = pgm_read_byte(&EMG_TABLE[i].code);
        if (tableCode == code) {
            // PROGMEM'den label'ı oku — ESP32'de PROGMEM aslında flash-mapped,
            // doğrudan pointer erişimi güvenlidir (AVR'den farklı olarak)
            return EMG_TABLE[i].label;
        }
    }
    // Bilinmeyen kod — fallback
    snprintf(emgFallbackBuf, sizeof(emgFallbackBuf), "Acil Durum #%d", code);
    return emgFallbackBuf;
}

int sendEmgPacket(const String& originId, unsigned long seq, int ttl,
                  int hopCount, unsigned long timestamp, uint8_t code) {
    char pkt[MAX_PACKET_SIZE];
    int pktSize = snprintf(pkt, sizeof(pkt), "%s%c%s%c%lu%c%d%c%d%c%lu%c%d\n",
        EMG_PREFIX, MESH_SEPARATOR,
        originId.c_str(), MESH_SEPARATOR,
        seq, MESH_SEPARATOR,
        ttl, MESH_SEPARATOR,
        hopCount, MESH_SEPARATOR,
        timestamp, MESH_SEPARATOR,
        (int)code);

    if (pktSize <= 0 || pktSize >= (int)sizeof(pkt)) {
        Serial.println("[LoRa EMG TX] HATA: Paket boyutu geçersiz!");
        return 0;
    }

    // Thread-safe UART TX
    uartTransmit(pkt, pktSize);

    xSemaphoreTake(xStatsMutex, portMAX_DELAY);
    totalTxCount++;
    xSemaphoreGive(xStatsMutex);

    Serial.printf("[LoRa EMG TX] (%dB) %s", pktSize, pkt);
    return pktSize;
}

void sendLocalEmergency(uint8_t code) {
    unsigned long seq = msgSequence++;
    String msgId = String(DEVICE_ID) + ":" + String(seq);
    markMessageSeen(msgId);

    unsigned long ts = millis();

    // EMG paketi gönder
    int pktSize = sendEmgPacket(DEVICE_ID, seq, MESH_DEFAULT_TTL, 0, ts, code);

    // Lookup text — chat geçmişinde gösterilecek
    const char* emgText = lookupEmgText(code);
    String displayText = String("[ACİL] ") + emgText;

    // Yerel geçmişe ekle (durum: 0 = gönderiliyor)
    uint32_t histId = addMessageToHistory(
        String(DEVICE_ID), displayText, false, 0,
        String(DEVICE_ID), seq, ts, 0, 0, pktSize);

    // Bekleyen kuyruğa ekle — Software Timer otomatik başlar
    // EMG için user=DEVICE_ID, msg=code string olarak saklanır (retry için)
    addToPendingQueue(DEVICE_ID, seq, MESH_DEFAULT_TTL,
                      String(DEVICE_ID), String((int)code), histId, pktSize);

    // Ekrana yerel EMG bildirimi
    displayNotifyEmergency(DEVICE_ID, code, 0, true);
}

void processEmgPacket(const char* raw, uint16_t len) {
    if (len == 0) return;

    // Çalışma buffer'ı — stack'te
    char buf[MAX_PACKET_SIZE];
    uint16_t copyLen = (len < sizeof(buf) - 1) ? len : sizeof(buf) - 1;
    memcpy(buf, raw, copyLen);
    buf[copyLen] = '\0';

    // Trim
    char* p = buf;
    while (*p == ' ' || *p == '\t') p++;
    char* end = p + strlen(p) - 1;
    while (end > p && (*end == ' ' || *end == '\t' || *end == '\n' || *end == '\r')) *end-- = '\0';

    // Alanları ayır: EMG|originId|seq|ttl|hopCount|timestamp|code (7 alan)
    char* fields[7] = {NULL};
    int fieldCount = 0;
    char* token = p;

    for (int i = 0; i < 7 && token; i++) {
        fields[i] = token;
        fieldCount++;
        if (i < 6) {
            char* sep = strchr(token, MESH_SEPARATOR);
            if (sep) {
                *sep = '\0';
                token = sep + 1;
            } else {
                token = NULL;
            }
        }
    }

    if (fieldCount < 7 || strcmp(fields[0], EMG_PREFIX) != 0) {
        Serial.printf("[EMG RX] Geçersiz EMG paketi (%d alan)\n", fieldCount);
        return;
    }

    String originId     = String(fields[1]);
    unsigned long seq   = strtoul(fields[2], NULL, 10);
    int ttl             = atoi(fields[3]);
    int hopCount        = atoi(fields[4]);
    unsigned long remoteTs = strtoul(fields[5], NULL, 10);
    uint8_t code        = (uint8_t)atoi(fields[6]);

    // Dedup kontrolü
    String msgIdStr = originId + ":" + String(seq);
    if (isMessageSeen(msgIdStr)) {
        Serial.println("[EMG RX] Tekrar EMG atlandı: " + msgIdStr);
        return;
    }
    markMessageSeen(msgIdStr);

    // Kendi mesajımız mı?
    if (originId == DEVICE_ID) {
        Serial.println("[EMG RX] Kendi EMG'miz geri geldi, atlanıyor: " + msgIdStr);
        return;
    }

    // ISR tabanlı non-blocking sinyal kalitesi
    int rssi = estimateSignalQuality();

    xSemaphoreTake(xStatsMutex, portMAX_DELAY);
    totalRxCount++;
    lastRxTimestamp = millis();
    xSemaphoreGive(xStatsMutex);

    // Lookup text
    const char* emgText = lookupEmgText(code);
    String displayText = String("[ACİL] ") + emgText;

    int pktSize = len;

    Serial.printf("[EMG RX] Node=%s Seq=%lu Code=%d Hops=%d RSSI≈%ddBm → %s (%dB)\n",
        originId.c_str(), seq, code, hopCount, rssi, emgText, pktSize);

    // Chat geçmişine ekle (user = originNode, remote = true, status = 3 = gelen)
    addMessageToHistory(originId, displayText, true, 3,
        originId, seq, remoteTs, hopCount, rssi, pktSize);

    // ACK gönder
    sendACK(originId, seq);

    // Ekrana gelen EMG bildirimi
    displayNotifyEmergency(originId.c_str(), code, rssi, false);

    // Mesh Relay
    if (ttl > 1) {
        sendEmgPacket(originId, seq, ttl - 1, hopCount + 1, remoteTs, code);
        xSemaphoreTake(xStatsMutex, portMAX_DELAY);
        totalRelayCount++;
        xSemaphoreGive(xStatsMutex);
        Serial.printf("[EMG RELAY] TTL=%d Hops=%d\n", ttl - 1, hopCount + 1);
    }
}
