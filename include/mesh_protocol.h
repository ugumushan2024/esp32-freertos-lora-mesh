#ifndef MESH_PROTOCOL_H
#define MESH_PROTOCOL_H

#include "config.h"

// ==================== ACK BEKLEYEN MESAJLAR KUYRUĞU ====================
//
// Her gönderilen mesaj için bağımsız FreeRTOS Software Timer oluşturulur.
// Timer, ACK_TIMEOUT_MS sonra ackTimeoutCallback'i tetikler.
// millis() tabanlı polling tamamen kaldırılmıştır.
//
// lastRetryTime alanı kaldırıldı — timer mekanizması bunu otomatik yönetir.
// historyIndex yerine messageId (uint32_t) kullanılır — dairesel kuyruk uyumlu.
// ====================================================================

struct PendingMessage {
    bool          active;       // Bu slot kullanılıyor mu
    String        originId;     // Kaynak cihaz ID
    unsigned long seq;          // Mesaj sıra numarası
    int           ttl;          // TTL
    String        user;         // Kullanıcı adı
    String        msg;          // Mesaj içeriği
    unsigned long sentTime;     // İlk gönderim zamanı (RTT hesabı için)
    int           retryCount;   // Kaç kez gönderildi
    uint32_t      messageId;    // chatHistory'deki benzersiz mesaj ID'si
    int           packetSize;   // Paket boyutu
    TimerHandle_t ackTimer;     // FreeRTOS Software Timer handle
};

// ==================== GLOBAL DEĞİŞKENLER ====================
extern PendingMessage pendingQueue[PENDING_QUEUE_SIZE];
extern unsigned long msgSequence;

// ==================== İSTATİSTİKLER ====================
extern volatile unsigned long totalTxCount;
extern volatile unsigned long totalRxCount;
extern volatile unsigned long totalAckOk;
extern volatile unsigned long totalAckFail;
extern volatile unsigned long totalRetryCount;
extern volatile unsigned long totalRelayCount;
extern volatile unsigned long lastRxTimestamp;

// ==================== UYKU / SÜREKLİ ÇALIŞMA MODU ====================
extern volatile bool sleepModeEnabled;
extern volatile bool deviceAwake;

// ==================== DEDUP FONKSİYONLARI ====================
bool isMessageSeen(const String& msgId);
void markMessageSeen(const String& msgId);

// ==================== PROTOKOL FONKSİYONLARI ====================

/**
 * Mesh formatında LoRa paketi oluşturur ve gönderir.
 * uart_write_bytes() + xUartTxMutex ile thread-safe.
 * v3 format: MESH|originId|seq|ttl|hopCount|timestamp|user|msg\n
 * Döndürülen değer: paket boyutu (byte)
 */
int sendLoRaPacket(const String& originId, unsigned long seq, int ttl, int hopCount,
                    unsigned long timestamp, const String& user, const String& msg);

/**
 * ACK paketi gönderir. uart_write_bytes() ile thread-safe.
 * v3 format: ACK|originId|seq|myDeviceId|ackTimestamp\n
 */
void sendACK(const String& originId, unsigned long seq);

/**
 * Bekleyen mesaj kuyruğuna ekler ve FreeRTOS Software Timer başlatır.
 * Timer, ACK_TIMEOUT_MS sonra ackTimeoutCallback'i çağırır.
 */
void addToPendingQueue(const String& originId, unsigned long seq, int ttl,
                       const String& user, const String& msg, uint32_t msgId, int pktSize);

/**
 * Bu cihazdan yeni mesaj gönderir (Web arayüzünden çağrılır).
 */
void sendLocalMessage(const String& user, const String& msg);

/**
 * Gelen ACK paketini işler. İlgili Software Timer durdurulur ve silinir.
 * v3 format: ACK|originId|seq|ackFromId|ackTimestamp
 */
void processACKPacket(const char* raw, uint16_t len);

/**
 * LoRa'dan gelen doğrulanmış paketi ayrıştırır ve işler.
 * State machine tarafından doğrulandıktan sonra çağrılır.
 * v3 format: MESH|originId|seq|ttl|hopCount|timestamp|user|mesaj
 *
 * NOT: Bu fonksiyon artık const String& değil, const char* + len alır.
 * String oluşturma maliyeti sadece geçerli paketler için yapılır.
 */
void processLoRaPacket(const char* raw, uint16_t len);

/**
 * FreeRTOS Software Timer callback'i.
 * ACK timeout'u dolduğunda çağrılır — retry veya fail işlemi yapar.
 * checkPendingMessages() fonksiyonunun yerini almıştır.
 */
void ackTimeoutCallback(TimerHandle_t xTimer);

// ==================== ACİL DURUM (EMG) MODÜLÜ ====================

/**
 * PROGMEM Lookup Table yapısı — Flash'ta tutulur, heap kullanmaz.
 */
struct EmgEntry {
    uint8_t     code;           // 1-255 arası benzersiz ID
    char        label[40];      // Kısa açıklama (Flash'ta kalır)
};

/**
 * PROGMEM tablosundan acil durum kodunu metin karşılığına çevirir.
 * Bilinmeyen kodlar için statik fallback string döner.
 */
const char* lookupEmgText(uint8_t code);

/**
 * EMG formatında LoRa paketi oluşturur ve gönderir.
 * Format: EMG|originId|seq|ttl|hopCount|timestamp|code\n
 * Döndürülen değer: paket boyutu (byte)
 */
int sendEmgPacket(const String& originId, unsigned long seq, int ttl,
                  int hopCount, unsigned long timestamp, uint8_t code);

/**
 * Web arayüzünden tetiklenen yerel acil durum mesajı gönderimi.
 * sendEmgPacket + addMessageToHistory + addToPendingQueue zinciri.
 */
void sendLocalEmergency(uint8_t code);

/**
 * Gelen EMG paketini ayrıştırır ve işler.
 * Dedup → chat geçmişi → ACK → relay.
 */
void processEmgPacket(const char* raw, uint16_t len);

#endif // MESH_PROTOCOL_H
