#ifndef CONFIG_H
#define CONFIG_H

#include <Arduino.h>

// ====================================================================
//  CIHAZ KONFİGÜRASYONU — HER ESP32 İÇİN FARKLI AYARLAYIN
// ====================================================================
//
//  Cihaz 1:  DEVICE_ID = "A"   WIFI_SSID = "LoRa_Chat_A"
//  Cihaz 2:  DEVICE_ID = "B"   WIFI_SSID = "LoRa_Chat_B"
//
//  Her iki cihaza da AYNI kodu yükleyin, sadece bu iki satırı değiştirin.
// ====================================================================

#define DEVICE_ID   "lora"              // Bu cihazın benzersiz kimliği

extern const char* WIFI_SSID;       // WiFi AP adı (her cihazda farklı)
extern const char* WIFI_PASS;       // WiFi AP şifresi

// ==================== LoRa Pin Tanımlamaları ====================
#define M0_PIN   4
#define M1_PIN   5
#define AUX_PIN  6
#define RX2_PIN  16
#define TX2_PIN  17

// ==================== UART YAPILANDIRMASI ====================
// ESP-IDF UART sürücüsü kullanılır (Arduino Serial2 yerine).
// UART_NUM_2 = ESP32 donanımsal UART2 portu.
#define LORA_UART_NUM       UART_NUM_2
#define LORA_UART_BAUD      9600
#define LORA_UART_BUF_SIZE  1024      // ESP-IDF dahili RX ring buffer boyutu

// ==================== MESH PROTOKOLÜ ====================
//
// LoRa paket formatı (v3 — timestamp & hop bilgisi dahil):
//   MESH|<originDeviceId>|<msgSeq>|<ttl>|<hopCount>|<timestamp>|<userName>|<mesaj>\n
//
// ACK paket formatı:
//   ACK|<originDeviceId>|<msgSeq>|<ackFromDeviceId>|<ackTimestamp>\n
//
// Örnek:
//   MESH|A|0012|3|0|123456|Ahmet|Selam herkese!\n
//   ACK|A|0012|B|123789\n
//
// originDeviceId : Mesajı ilk oluşturan cihazın ID'si
// msgSeq         : O cihazın mesaj sayacı (dedup için)
// ttl            : Time-To-Live, her relay'de 1 azalır
// hopCount       : Kaç node'dan geçtiği (her relay'de 1 artar)
// timestamp      : millis() değeri — mesajın oluşturulma zamanı
// userName       : Web'den mesaj gönderen kullanıcının adı
// mesaj          : Mesaj içeriği
// ====================================================================

#define MESH_PREFIX       "MESH"
#define ACK_PREFIX        "ACK"
#define MESH_SEPARATOR    '|'
#define MESH_DEFAULT_TTL  3     // Maksimum hop sayısı

// Paket doğrulama: separator (|) sayıları
// v3 MESH = 8 alan → 7 separator
// v2 MESH = 6 alan → 5 separator
// ACK     = 5 alan → 4 separator
#define MESH_V3_SEP_COUNT  7
#define MESH_V2_SEP_COUNT  5
#define ACK_SEP_COUNT      4
#define EMG_PREFIX         "EMG"
#define EMG_SEP_COUNT      6     // EMG|originId|seq|ttl|hopCount|timestamp|code → 6 separator (7 alan)
#define EMG_CODE_COUNT     15    // PROGMEM lookup table boyutu

// ==================== PAKET PARSER ====================
#define MAX_PACKET_SIZE    300   // Tek bir LoRa paketinin maksimum byte uzunluğu
#define RING_BUFFER_SIZE   1024  // Paket birleştirme ring buffer boyutu

// ==================== ACK & YENİDEN GÖNDERİM AYARLARI ====================
#define ACK_TIMEOUT_MS     3000   // ACK bekleme süresi (ms)
#define MAX_RETRIES        3      // Maksimum yeniden gönderim sayısı
#define PENDING_QUEUE_SIZE 10     // Eşzamanlı bekleyen mesaj sayısı

// ==================== UYKU MODU AYARLARI ====================
#define SLEEP_DURATION_US  30000000  // 30 saniye light sleep (mikrosaniye)

// ==================== MESAJ DEDUP ====================
#define DEDUP_CACHE_SIZE 30

// ==================== CHAT GEÇMİŞİ (PSRAM) ====================
// 2000 mesaj × ~300 byte ≈ 600KB — 8MB PSRAM için sorunsuz
#define MAX_MESSAGES 2000

// Mesaj struct sabit alan boyutları
#define MSG_USER_LEN    32
#define MSG_TEXT_LEN    256
#define MSG_NODE_LEN    8

// ==================== I2C OLED EKRAN ====================
// SSD1306 varsayılan. SH1106 kullanıyorsanız aşağıdaki satırı aktif edin:
// #define OLED_USE_SH1106

#define OLED_SDA_PIN        1       // I2C SDA pini (ESP32-S3 GPIO)
#define OLED_SCL_PIN        2       // I2C SCL pini (ESP32-S3 GPIO)
#define OLED_I2C_ADDR       0x3C    // SSD1306/SH1106 varsayılan I2C adresi
#define OLED_WIDTH          128
#define OLED_HEIGHT         64

// Display FreeRTOS Task konfigürasyonu
#define DISPLAY_TASK_STACK  4096    // 4KB stack (U8g2 page buffer ~128B)
#define DISPLAY_TASK_PRIO   0       // En düşük öncelik — LoRa/Web asla bloklanmaz
#define DISPLAY_QUEUE_SIZE  8       // Queue derinliği (overflow = sessiz atılma)
#define DISPLAY_REFRESH_MS  500     // Minimum ekran yenileme aralığı (ms)
#define DISPLAY_BOOT_MS     2000    // Boot ekranı gösterim süresi (ms)
#define DISPLAY_EMG_INVERT_MS 10000 // EMG invert modu süresi (ms)

// Display mesaj struct sabit alan boyutları
#define DISP_SENDER_LEN     32      // Gönderen ID max karakter
#define DISP_MSG_LEN        51      // Mesaj içeriği max karakter

#endif // CONFIG_H
