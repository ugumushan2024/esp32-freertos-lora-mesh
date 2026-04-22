#ifndef DISPLAY_MANAGER_H
#define DISPLAY_MANAGER_H

#include "config.h"

// ==================== FSM DURUM TANIMLARI ====================
//
// 4 ana durum — dispatch table ile O(1) yönlendirme.
// Her durumun kendi inputHandler ve drawHandler fonksiyonu vardır.
// ====================================================================

enum DisplayState : uint8_t {
    STATE_HOME      = 0,    // Ana ekran: Uptime, Node ID, son mesaj/ACK
    STATE_INBOX     = 1,    // Gelen kutusu: Chat history gezinme
    STATE_SEND_CAT  = 2,    // Kategori seçimi: SAĞLIK | YARDIM | TEHLİKE
    STATE_SEND_MSG  = 3,    // Mesaj seçimi ve gönderim
    STATE_COUNT     = 4     // Toplam durum sayısı (dispatch table boyutu)
};

// ==================== BUTON TANIMLARI ====================
//
// Non-blocking debounce: Her buton için son basım zamanı ve
// önceki/güncel durum takip edilir. Polling ile çalışır,
// ISR kullanılmaz — task döngüsünde kontrol edilir.
// ====================================================================

enum ButtonId : uint8_t {
    BTN_LEFT   = 0,
    BTN_RIGHT  = 1,
    BTN_OK     = 2,
    BTN_CANCEL = 3
};

struct Button {
    uint8_t       pin;              // GPIO pin numarası
    bool          lastState;        // Önceki okunan durum (HIGH = basılı değil)
    bool          currentState;     // Güncel filtrelenmiş durum
    unsigned long lastDebounceTime; // Son durum değişim zamanı (millis)
    bool          pressed;          // Bu döngüde yeni basım algılandı mı (tek vuruş)
};

// ==================== EKRAN OLAY TİPLERİ ====================
enum DisplayEventType : uint8_t {
    DISP_EVT_BOOT,          // Açılış ekranı
    DISP_EVT_NORMAL_MSG,    // Normal MESH mesajı geldi/gitti
    DISP_EVT_EMG_MSG,       // Acil durum mesajı geldi/gitti
    DISP_EVT_STATUS_UPDATE, // RSSI/pending güncelleme (periyodik)
    DISP_EVT_ACK_OK,        // ACK başarılı
    DISP_EVT_ACK_FAIL       // ACK başarısız (max retry)
};

// ==================== QUEUE MESAJ YAPISI (SABİT BOYUTLU) ====================
//
// sizeof(DisplayEvent) ≈ 107 byte
// Queue derinliği 8 → ~856 byte toplam (internal RAM)
// String sınıfı KULLANILMAZ — sabit char dizileri.
//
// Producer'lar: loraRxTask, webTask, Timer callback
// Consumer: vDisplayTask (tek)
// Senkronizasyon: FreeRTOS Queue (lock-free, ISR-safe)
// ====================================================================

struct DisplayEvent {
    DisplayEventType type;                    // Olay tipi
    char             sender[DISP_SENDER_LEN]; // Gönderen Node ID
    char             message[DISP_MSG_LEN];   // Mesaj içeriği veya EMG lookup text
    int              rssi;                    // RSSI değeri (dBm)
    int              pendingCount;            // Bekleyen mesaj sayısı
    uint8_t          emgCode;                 // EMG kodu (0 = EMG değil)
    bool             isOutgoing;              // true = giden, false = gelen
};

// ==================== DISPATCH TABLE TİP TANIMLARI ====================
//
// Her FSM durumu için:
//   InputHandler: Buton girişlerini işler, gerekirse durum geçişi yapar
//   DrawHandler:  U8g2 ile ilgili durumun ekranını çizer
//
// vDisplayTask içinde:
//   inputHandlers[currentState](buttons);
//   drawHandlers[currentState]();
// ====================================================================

typedef void (*InputHandler)(Button buttons[BTN_COUNT]);
typedef void (*DrawHandler)(void);

// ==================== FreeRTOS HANDLE'LARI ====================
extern QueueHandle_t  xDisplayQueue;
extern TaskHandle_t   displayTaskHandle;

// ==================== API FONKSİYONLARI ====================

/**
 * Display donanımını (U8g2 + I2C) ve FreeRTOS Queue'yu başlatır.
 * Buton GPIO pinlerini INPUT_PULLUP olarak yapılandırır.
 * Boot ekranı gösterir (Node_[DEVICE_ID] + sistem bilgisi).
 * setup() içinde, mutex'ler oluşturulduktan SONRA çağrılmalıdır.
 */
void initDisplay();

/**
 * FreeRTOS Display Task'ı oluşturur (düşük öncelik, core pinning yok).
 * initDisplay() çağrıldıktan SONRA çağrılmalıdır.
 */
void startDisplayTask();

/**
 * Queue'ya normal mesaj olayı gönderir (non-blocking, xQueueSend timeout=0).
 * Queue doluysa mesaj sessizce atılır — kritik yol asla bloklanmaz.
 *
 * @param node     Kaynak cihaz ID (char*, null-terminated)
 * @param user     Kullanıcı adı (char*, null-terminated)
 * @param msg      Mesaj içeriği (char*, null-terminated)
 * @param rssi     Sinyal kalitesi (dBm)
 * @param outgoing true = yerel gönderim, false = uzak alım
 */
void displayNotifyMessage(const char* node, const char* user, const char* msg, int rssi, bool outgoing);

/**
 * Queue'ya EMG mesaj olayı gönderir (non-blocking).
 * PROGMEM lookup otomatik yapılır ve message alanına yazılır.
 *
 * @param sender   Gönderen cihaz ID (char*)
 * @param emgCode  Acil durum kodu (1-255)
 * @param rssi     Sinyal kalitesi (dBm)
 * @param outgoing true = yerel gönderim, false = uzak alım
 */
void displayNotifyEmergency(const char* sender, uint8_t emgCode, int rssi, bool outgoing);

/**
 * Queue'ya durum güncelleme olayı gönderir (non-blocking).
 * loraRxTask tarafından periyodik olarak çağrılır (~2 saniyede bir).
 *
 * @param rssi         Güncel RSSI tahmini (dBm)
 * @param pendingCount Bekleyen (ACK beklenen) mesaj sayısı
 */
void displayNotifyStatus(int rssi, int pendingCount);

/**
 * Queue'ya ACK sonucu olayı gönderir (non-blocking).
 * processACKPacket() ve ackTimeoutCallback() tarafından çağrılır.
 *
 * @param sender  İlgili mesajın gönderen ID'si (char*)
 * @param success true = ACK alındı, false = max retry aşıldı
 */
void displayNotifyAck(const char* sender, bool success);

#endif // DISPLAY_MANAGER_H
