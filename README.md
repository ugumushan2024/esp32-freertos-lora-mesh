# LoRa Mesh Chat - Sistem Mimarisi ve Teknik Dokümantasyon

Bu belge, ESP32 ve Ebyte LoRa modülleri üzerine inşa edilmiş, merkeziyetsiz (decentralized) ve mesh yetenekli mesajlaşma sisteminin teknik yapısını açıklar. Sistem, internet altyapısının olmadığı afet ve acil durum senaryoları için optimize edilmiştir.

## 🚀 Genel Bakış
Sistem, her bir cihazın (node) hem bir uç birim hem de bir tekrarlayıcı (relay) olarak çalıştığı bir ağ yapısı kurar. Kullanıcılar, cihazın oluşturduğu WiFi ağına bağlanarak bir web arayüzü üzerinden gerçek zamanlı mesajlaşabilirler.

## 📊 Sistem Mimarisi (FreeRTOS)
ESP32'nin çift çekirdekli mimarisi kullanılarak iş yükü iki ana gruba ayrılmıştır:

### 1. Core 0: LoRa ve Ağ Yönetimi (`loraRxTask`)
*   **Düşük Seviye Sürücü:** ESP-IDF native UART driver kullanılarak kesme (interrupt) tabanlı veri alımı yapılır.
*   **Packet Parser:** Gelen ham veriler, özel bir State Machine (Durum Makinesi) aracılığıyla doğrulanır ve paket türlerine (MESH, ACK, EMG) ayrıştırılır.
*   **Mesh Mantığı:** Gelen paketlerin TTL (Time-To-Live) kontrolü ve deduplication (mükerrer kayıt engelleme) işlemleri burada yapılır.
*   **ACK Yönetimi:** Gönderilen mesajların ulaşıp ulaşmadığı FreeRTOS Yazılım Zamanlayıcıları (Software Timers) ile takip edilir.

### 2. Core 1: Kullanıcı Arayüzü ve Web Servisleri (`webTask`)
*   **WiFi Access Point:** Cihaz kendi WiFi ağını yayınlar.
*   **Captive Portal:** Kullanıcı ağa bağlandığında otomatik olarak chat arayüzüne yönlendirilir.
*   **Web Server:** Mesaj gönderimi, geçmişin görüntülenmesi ve sistem istatistikleri için REST API sağlar.
*   **Asenkron İletişim:** Web arayüzünden gelen mesajlar, Core 0'daki gönderim kuyruğuna güvenli bir şekilde (mutex korumalı) iletilir.

---

## 📡 Protokol Yapısı (Mesh v3)
Sistem, metin tabanlı ve pipe (`|`) ayraçlı bir protokol kullanır.

### 1. Standart Mesaj (MESH)
`MESH|originId|seq|ttl|hopCount|timestamp|user|mesaj\n`
*   **originId:** Mesajı ilk oluşturan cihazın kimliği (Örn: "A").
*   **seq:** Cihazın yerel mesaj sayacı.
*   **ttl:** Maksimum sıçrama sayısı (her relay'de 1 azalır).
*   **hopCount:** Mesajın kaç cihazdan geçtiği.

### 2. Acil Durum Mesajı (EMG)
`EMG|originId|seq|ttl|hopCount|timestamp|code\n`
*   **code:** Önceden tanımlanmış acil durum kodudur (1: Tıbbi Yardım, 2: Tahliye vb.).
*   **Lookup Table:** Kodların metin karşılıkları cihazın Flash belleğinde (PROGMEM) tutulur, böylece düşük bant genişliğinde zengin içerik aktarılır.

### 3. Onay Paketi (ACK)
`ACK|originId|seq|ackFromId|ackTimestamp\n`
*   Mesajın hedefine ulaştığını bildirmek için kullanılır. ACK gelmezse sistem otomatik olarak `MAX_RETRIES` kadar yeniden deneme yapar.

---

## 🛠️ Öne Çıkan Teknik Özellikler

### 💾 PSRAM Dairesel Kuyruk (Circular Buffer)
Mesaj geçmişi, ESP32'nin PSRAM belleğinde dairesel bir kuyruk yapısında tutulur.
*   **Kapasite:** 2000 mesaj.
*   **Avantaj:** Bellek fragmantasyonu (fragmentation) oluşmaz ve eski mesajlar otomatik olarak en yenilerle yer değiştirir.

### ⚡ Non-Blocking ACK Mekanizması
Mesaj gönderildiğinde ana döngüyü bloklamayan bir FreeRTOS timer başlatılır. Bu sayede cihaz, bir mesajın onayını beklerken diğer işlemleri yapmaya ve yeni mesajlar almaya devam edebilir.

### 📶 AUX Pin ISR Tabanlı Sinyal Tahmini
Ebyte modüllerinde donanımsal RSSI her zaman stabil olmayabildiği için, AUX pininin meşguliyet süresi üzerinden yazılımsal bir sinyal kalitesi (`estimateSignalQuality`) hesaplanır.

---

## 📂 Dosya Yapısı ve Görevleri

| Dosya | Görev |
| :--- | :--- |
| `main.cpp` | Sistem başlangıcı, görevlerin (tasks) oluşturulması. |
| `mesh_protocol.cpp` | Paket oluşturma, ayrıştırma ve mesh yönlendirme mantığı. |
| `lora_utils.cpp` | UART sürücü yönetimi, AUX kesmesi ve Parser State Machine. |
| `web_server.cpp` | REST API endpoint'leri ve WiFi/DNS yönetimi. |
| `web_page.cpp` | Web arayüzü (HTML/CSS/JS) içeriği. |
| `chat_history.cpp` | PSRAM üzerindeki mesaj kuyruğu yönetimi. |
| `config.h` | Pin tanımlamaları, protokol limitleri ve cihaz ayarları. |

---

## 🔧 Kurulum ve Derleme
1. **PlatformIO** eklentisini (VS Code) yükleyin.
2. `include/config.h` dosyasından `DEVICE_ID` değerini her cihaz için farklı ("A", "B", "C"...) ayarlayın.
3. Donanım bağlantılarını (M0, M1, AUX, RX/TX) `config.h` içindeki pinlere göre yapın.
4. `Upload` butonu ile cihazlara yükleyin.

---
> [!NOTE]
> Bu proje, yüksek güvenilirlik ve düşük gecikme süresi hedeflenerek tamamen asenkron bir yapıda geliştirilmiştir.
