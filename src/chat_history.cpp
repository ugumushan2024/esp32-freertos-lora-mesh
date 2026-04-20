#include "chat_history.h"
#include "lora_utils.h"

// ==================== PSRAM GLOBAL DEĞİŞKENLER ====================

Message* chatHistory           = nullptr;  // PSRAM'de tahsis edilecek
volatile int chatHead          = 0;        // Sonraki yazılacak pozisyon
volatile int chatCount         = 0;        // Mevcut mesaj sayısı
volatile uint32_t nextMessageId = 0;       // Monoton artan benzersiz ID

// ==================== PSRAM TAHSİSİ ====================
//
// ps_malloc(): heap_caps_malloc(size, MALLOC_CAP_SPIRAM) için Arduino wrapper.
// 2000 × sizeof(Message) ≈ 616KB — 8MB PSRAM için sorunsuz.
//
// Neden statik dizi değil?
//   - EXT_RAM_ATTR ile statik dizi de PSRAM'e yerleştirilebilir,
//     ancak dinamik tahsis daha esnek (boyut runtime'da değiştirilebilir)
//     ve tahsis başarısını kontrol edebiliriz.
//   - memset ile sıfırlama garantisi.
//
// Fallback: PSRAM yoksa veya tahsis başarısızsa internal heap denenir.
// ====================================================================

void initChatHistory() {
    size_t totalSize = MAX_MESSAGES * sizeof(Message);

    if (psramFound()) {
        chatHistory = (Message*)ps_malloc(totalSize);
        if (chatHistory) {
            memset(chatHistory, 0, totalSize);
            Serial.printf("[PSRAM] chatHistory tahsis edildi: %d mesaj × %d byte = %d KB\n",
                          MAX_MESSAGES, (int)sizeof(Message), (int)(totalSize / 1024));
            Serial.printf("[PSRAM] Boş PSRAM: %d KB / %d KB\n",
                          (int)(ESP.getFreePsram() / 1024),
                          (int)(ESP.getPsramSize() / 1024));
            return;
        }
        Serial.println("[PSRAM] HATA: ps_malloc başarısız! Internal heap'e düşülüyor...");
    } else {
        Serial.println("[PSRAM] UYARI: PSRAM bulunamadı! Internal heap kullanılacak.");
    }

    // Fallback: internal heap (MAX_MESSAGES küçültülebilir)
    chatHistory = (Message*)calloc(MAX_MESSAGES, sizeof(Message));
    if (!chatHistory) {
        Serial.println("[FATAL] Bellek tahsisi tamamen başarısız! Sistem durduruluyor.");
        while (true) { vTaskDelay(pdMS_TO_TICKS(1000)); }
    }
    Serial.printf("[HEAP] chatHistory internal heap'te tahsis edildi: %d KB\n",
                  (int)(totalSize / 1024));
}

// ==================== DAİRESEL KUYRUK İŞLEMLERİ ====================
//
// Ekleme (addMessageToHistory):
//   1. chatHistory[chatHead]'e yaz
//   2. chatHead = (chatHead + 1) % MAX_MESSAGES
//   3. chatCount = min(chatCount + 1, MAX_MESSAGES)
//   → Kuyruk doluysa en eski mesajın üzerine yazılır (FIFO)
//   → Shift/copy maliyeti YOK — O(1)
//
// Okuma sırası (en eski → en yeni, getMessages için):
//   start = (chatHead - chatCount + MAX_MESSAGES) % MAX_MESSAGES
//   for (i = 0; i < chatCount; i++)
//       idx = (start + i) % MAX_MESSAGES
//
// Arama (findMessageById):
//   En yeniden en eskiye arar — pending mesajlar her zaman yeni olduğundan
//   ortalama O(1) karmaşıklık.
// ====================================================================

uint32_t addMessageToHistory(const String& user, const String& text, bool isRemote, int status,
                              const String& originNode, unsigned long msgSeqNum, unsigned long ts,
                              int hops, int rssi, int pktSize) {
    xSemaphoreTake(xChatMutex, portMAX_DELAY);

    int idx = chatHead;

    // Benzersiz ID ata
    chatHistory[idx].id = nextMessageId++;

    // Sabit boyutlu char dizilerine güvenli kopyalama
    strncpy(chatHistory[idx].user, user.c_str(), MSG_USER_LEN - 1);
    chatHistory[idx].user[MSG_USER_LEN - 1] = '\0';

    strncpy(chatHistory[idx].text, text.c_str(), MSG_TEXT_LEN - 1);
    chatHistory[idx].text[MSG_TEXT_LEN - 1] = '\0';

    chatHistory[idx].isRemote   = isRemote;
    chatHistory[idx].status     = status;

    strncpy(chatHistory[idx].originNode, originNode.c_str(), MSG_NODE_LEN - 1);
    chatHistory[idx].originNode[MSG_NODE_LEN - 1] = '\0';

    chatHistory[idx].msgSeq     = msgSeqNum;
    chatHistory[idx].timestamp  = ts;
    chatHistory[idx].localTimestamp = millis();  // Bu cihazın yerel zamanı (sıralama için)
    chatHistory[idx].hopCount   = hops;
    chatHistory[idx].rssi       = rssi;
    chatHistory[idx].rtt        = 0;
    chatHistory[idx].retryCount = 0;
    chatHistory[idx].packetSize = pktSize;

    // Dairesel kuyruk ilerletme
    chatHead = (chatHead + 1) % MAX_MESSAGES;
    if (chatCount < MAX_MESSAGES) chatCount++;

    uint32_t retId = chatHistory[idx].id;
    xSemaphoreGive(xChatMutex);

    return retId;
}

int findMessageById(uint32_t msgId) {
    // En yeniden en eskiye ara — pending mesajlar yeni olduğundan hızlı bulunur
    for (int i = 0; i < chatCount; i++) {
        int idx = (chatHead - 1 - i + MAX_MESSAGES) % MAX_MESSAGES;
        if (chatHistory[idx].id == msgId) return idx;
    }
    return -1;
}

void updateMessageStatus(uint32_t msgId, int newStatus) {
    xSemaphoreTake(xChatMutex, portMAX_DELAY);
    int idx = findMessageById(msgId);
    if (idx >= 0) {
        chatHistory[idx].status = newStatus;
    }
    xSemaphoreGive(xChatMutex);
}

void updateMessageMeta(uint32_t msgId, unsigned long rtt, int retries) {
    xSemaphoreTake(xChatMutex, portMAX_DELAY);
    int idx = findMessageById(msgId);
    if (idx >= 0) {
        chatHistory[idx].rtt        = rtt;
        chatHistory[idx].retryCount = retries;
    }
    xSemaphoreGive(xChatMutex);
}
