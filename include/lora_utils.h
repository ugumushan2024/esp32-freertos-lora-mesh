#ifndef LORA_UTILS_H
#define LORA_UTILS_H

#include "config.h"
#include "driver/uart.h"

// ==================== FreeRTOS SENKRONIZASYON ====================
extern SemaphoreHandle_t xChatMutex;     // chatHistory erişimi için mutex
extern SemaphoreHandle_t xUartTxMutex;   // UART2 TX erişimi için mutex (uart_write_bytes)
extern SemaphoreHandle_t xPendingMutex;  // PendingQueue erişimi için mutex
extern SemaphoreHandle_t xStatsMutex;    // İstatistik erişimi için mutex

// Task handle'ları
extern TaskHandle_t loraTaskHandle;
extern TaskHandle_t webTaskHandle;

// UART event queue (ESP-IDF uart_driver_install tarafından oluşturulur)
extern QueueHandle_t uartEventQueue;

// ==================== AUX PİN ISR MİMARİSİ ====================
//
// LoRa modülünün AUX pini:
//   HIGH = modül hazır/boşta
//   LOW  = meşgul (veri alıyor/gönderiyor)
//
// ISR, her kenar değişiminde (CHANGE) micros() zamanını kaydeder.
// Sinyal kalitesi, AUX'un LOW kaldığı süre üzerinden non-blocking hesaplanır.
// ISR ayrıca loraRxTask'ı xTaskNotifyFromISR ile uyandırır.
// ====================================================================

extern volatile unsigned long auxLastFallTime;      // Son düşen kenar zamanı (µs)
extern volatile unsigned long auxLastRiseTime;      // Son yükselen kenar zamanı (µs)
extern volatile unsigned long auxLowDuration;       // Son ölçülen LOW süresi (µs)
extern volatile unsigned long auxSnapshotDuration;  // Paket anında kaydedilen LOW süresi (µs)
extern volatile bool          auxSnapshotReady;     // Snapshot okunmaya hazır mı?

/**
 * AUX pini ISR'ını kurar (attachInterrupt, CHANGE modu).
 * setup() içinde çağrılmalıdır.
 */
void initAuxInterrupt();

/**
 * AUX pin kesme sürelerine dayalı non-blocking sinyal kalitesi tahmini.
 * Blocking while döngüsü YOKTUR — sadece son ISR ölçümünü okur.
 *
 * Döndürülen değer: -30 (çok güçlü) ile -120 (çok zayıf) arasında tahmini dBm
 */
int estimateSignalQuality();

/**
 * RSSI değerini insan okunur sinyal çubuklarına çevirir (1-5)
 */
int rssiToBars(int rssi);

// ==================== ESP-IDF UART SÜRÜCÜSÜ ====================
//
// Arduino Serial2 tamamen terk edilmiştir.
// RX: uart_driver_install() + event queue → loraRxTask tarafından işlenir
// TX: uart_write_bytes() + xUartTxMutex koruması
// ====================================================================

/**
 * ESP-IDF UART2 sürücüsünü kurar (event queue ile).
 * Serial2.begin() yerine kullanılır. setup() içinde çağrılmalıdır.
 */
void initUartDriver();

/**
 * UART2 üzerinden thread-safe veri gönderir.
 * Serial2.print() yerine kullanılır.
 */
void uartTransmit(const char* data, size_t len);

// ==================== PAKET PARSER STATE MACHİNE ====================
//
// UART'dan gelen byte'lar bir state machine ile işlenir:
//   IDLE      → İlk geçerli byte bekliyor
//   RECEIVING → Byte'lar birikiyor, separator sayılıyor
//
// '\n' alındığında separator sayısı doğrulanır:
//   MESH v3: tam 7 adet '|' (8 alan)
//   MESH v2: tam 5 adet '|' (6 alan)  — geriye uyumluluk
//   ACK:     tam 4 adet '|' (5 alan)
//
// Doğrulama başarısızsa paket sessizce atılır (false framing koruması).
// ====================================================================

enum PacketParseState : uint8_t {
    PKT_IDLE,       // Geçerli byte bekliyor
    PKT_RECEIVING   // Byte biriktiriyor
};

struct PacketParser {
    uint8_t  buf[MAX_PACKET_SIZE]; // Paket birleştirme tamponu
    uint16_t len;                  // Mevcut tampon uzunluğu
    uint8_t  separatorCount;       // Sayılan '|' karakter adedi
    PacketParseState state;        // Mevcut durum
};

/**
 * Parser'ı başlangıç durumuna getirir.
 */
void parserInit(PacketParser* p);

/**
 * Tek bir byte'ı state machine'e besler.
 * Geçerli paket tamamlandığında processLoRaPacket() otomatik çağrılır.
 */
void parserFeedByte(PacketParser* p, uint8_t byte);

/**
 * Tamamlanmış paketi doğrular (prefix + separator sayısı).
 * Döndürülen değer: true = geçerli paket, false = atılacak
 */
bool validatePacket(const char* buf, uint16_t len, uint8_t sepCount);

// ==================== YARDIMCI FONKSİYONLAR ====================

/**
 * Uptime'ı insan okunur formatta döndürür.
 */
String formatUptime(unsigned long ms);

#endif // LORA_UTILS_H
