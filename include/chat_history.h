#ifndef CHAT_HISTORY_H
#define CHAT_HISTORY_H

#include "config.h"

// ==================== MESAJ YAPISI (SABİT BOYUTLU) ====================
//
// String yerine sabit boyutlu char dizileri kullanılır:
//   - PSRAM'de bitişik bellek bloğu → cache-friendly erişim
//   - Heap fragmantasyonu riski SIFIR
//   - sizeof(Message) sabit ve öngörülebilir (~308 byte)
//
// 2000 mesaj × ~308 byte ≈ 616KB PSRAM — 8MB'nin %7.5'i
// ====================================================================

struct Message {
    uint32_t     id;                      // Monoton artan benzersiz kimlik
    char         user[MSG_USER_LEN];      // Kullanıcı adı (max 31 char + null)
    char         text[MSG_TEXT_LEN];      // Mesaj içeriği (max 255 char + null)
    bool         isRemote;                // true = LoRa üzerinden gelen
    int          status;                  // 0=gönderiliyor, 1=iletildi, 2=başarısız, 3=gelen
    char         originNode[MSG_NODE_LEN]; // Kaynak cihaz ID (ör: "A", "B")
    unsigned long msgSeq;                 // Mesaj sıra numarası
    unsigned long timestamp;              // millis() — mesajın oluşturulma zamanı (kaynak cihazda)
    unsigned long localTimestamp;          // millis() — bu cihazda alınma/oluşturulma zamanı
    int          hopCount;                // Kaç hop'tan geçtiği
    int          rssi;                    // Sinyal kalitesi tahmini (-dBm)
    unsigned long rtt;                    // Round-Trip Time (ms) — gönderilen mesajlar için
    int          retryCount;              // Kaç kez yeniden gönderildi
    int          packetSize;              // Paket boyutu (byte)
};

// ==================== PSRAM DAİRESEL KUYRUK (Circular Buffer) ====================
//
// Klasik FIFO dairesel kuyruk mimarisi:
//   chatHead  → Sonraki yazılacak pozisyon
//   chatCount → Mevcut mesaj sayısı (0..MAX_MESSAGES)
//
// Dolduğunda en eski mesajın üzerine yazılır (overwrite).
// Shift/copy maliyeti SIFIR — O(1) ekleme.
//
// Okuma sırası (en eski → en yeni):
//   for (i = 0; i < chatCount; i++)
//       idx = (chatHead - chatCount + i + MAX_MESSAGES) % MAX_MESSAGES
// ====================================================================

extern Message* chatHistory;        // PSRAM'de ps_malloc ile tahsis edilir
extern volatile int chatHead;       // Yazma pozisyonu
extern volatile int chatCount;      // Mevcut mesaj sayısı
extern volatile uint32_t nextMessageId; // Monoton artan ID sayacı

// ==================== FONKSİYON PROTOTIPLERI ====================

/**
 * PSRAM'de chatHistory dizisini tahsis eder.
 * setup() içinde, mutex'ler oluşturulduktan SONRA çağrılmalıdır.
 * PSRAM bulunamazsa fallback olarak internal heap kullanır.
 */
void initChatHistory();

/**
 * Dairesel kuyruğa yeni mesaj ekler. O(1) karmaşıklık.
 * Thread-safe (xChatMutex koruması).
 *
 * Döndürülen değer: mesajın benzersiz ID'si (uint32_t)
 * Bu ID, pending queue tarafından mesaj durumunu güncellemek için kullanılır.
 */
uint32_t addMessageToHistory(const String& user, const String& text, bool isRemote, int status,
                              const String& originNode, unsigned long msgSeqNum, unsigned long ts,
                              int hops, int rssi, int pktSize);

/**
 * Benzersiz ID ile mesaj arar. Thread-safe OLMAYAN — çağıran mutex almalı.
 * En yeniden en eskiye arar (O(1) ortalama — pending mesajlar yeni).
 *
 * Döndürülen değer: chatHistory dizisindeki indeks, bulunamazsa -1
 */
int findMessageById(uint32_t msgId);

/**
 * Belirli bir mesajın durumunu günceller (benzersiz ID ile).
 * Thread-safe (xChatMutex koruması).
 */
void updateMessageStatus(uint32_t msgId, int newStatus);

/**
 * Mesajın RTT ve retry bilgisini günceller (benzersiz ID ile).
 * Thread-safe (xChatMutex koruması).
 */
void updateMessageMeta(uint32_t msgId, unsigned long rtt, int retries);

#endif // CHAT_HISTORY_H
