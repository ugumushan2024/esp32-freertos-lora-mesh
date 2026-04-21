#include "web_server.h"
#include "web_page.h"
#include "chat_history.h"
#include "mesh_protocol.h"
#include "lora_utils.h"
#include <ArduinoJson.h>
#include <WiFi.h>

// ==================== GLOBAL SUNUCU NESNELERİ ====================
DNSServer dnsServer;
WebServer server(80);

// ==================== WEB SUNUCU ROTALARI ====================

void handleRoot() {
    server.send(200, "text/html", htmlPage);
}

// ==================== MESAJ SERVİSİ (DAİRESEL KUYRUK İTERASYONU) ====================
//
// ArduinoJson v7 — StaticJsonDocument<N> kaldırıldı, JsonDocument kullanılır.
// createNestedObject() kaldırıldı, add<JsonObject>() kullanılır.
//
// Dairesel kuyruk iterasyonu:
//   En eskiden (tail) en yeniye (head) doğru sıralı gezer.
//   start = (chatHead - chatCount + MAX_MESSAGES) % MAX_MESSAGES
//   for i in [0, chatCount): idx = (start + i) % MAX_MESSAGES
// ====================================================================

void handleGetMessages() {
    JsonDocument doc;
    JsonArray array = doc.to<JsonArray>();

    xSemaphoreTake(xChatMutex, portMAX_DELAY);

    int start = (chatHead - chatCount + MAX_MESSAGES) % MAX_MESSAGES;
    for (int i = 0; i < chatCount; i++) {
        int idx = (start + i) % MAX_MESSAGES;

        JsonObject obj = array.add<JsonObject>();
        obj["user"]    = chatHistory[idx].user;
        obj["text"]    = chatHistory[idx].text;
        obj["remote"]  = chatHistory[idx].isRemote;
        obj["status"]  = chatHistory[idx].status;
        obj["node"]    = chatHistory[idx].originNode;
        obj["seq"]     = chatHistory[idx].msgSeq;
        obj["ts"]      = chatHistory[idx].timestamp;
        obj["localTs"] = chatHistory[idx].localTimestamp;
        obj["hops"]    = chatHistory[idx].hopCount;
        obj["rssi"]    = chatHistory[idx].rssi;
        obj["rtt"]     = chatHistory[idx].rtt;
        obj["retry"]   = chatHistory[idx].retryCount;
        obj["pktSize"] = chatHistory[idx].packetSize;
    }

    xSemaphoreGive(xChatMutex);

    String output;
    serializeJson(doc, output);
    server.send(200, "application/json", output);
}

void handleGetStats() {
    JsonDocument doc;

    doc["uptime"]  = millis();
    doc["freeRam"] = ESP.getFreeHeap();
    doc["devId"]   = DEVICE_ID;
    doc["clients"] = WiFi.softAPgetStationNum();

    // PSRAM bilgisi eklendi
    if (psramFound()) {
        doc["freePsram"] = ESP.getFreePsram();
        doc["totalPsram"] = ESP.getPsramSize();
    }

    xSemaphoreTake(xStatsMutex, portMAX_DELAY);
    doc["tx"]      = totalTxCount;
    doc["rx"]      = totalRxCount;
    doc["ackOk"]   = totalAckOk;
    doc["ackFail"] = totalAckFail;
    doc["retry"]   = totalRetryCount;
    doc["relay"]   = totalRelayCount;
    doc["lastRx"]  = lastRxTimestamp;
    xSemaphoreGive(xStatsMutex);

    String output;
    serializeJson(doc, output);
    server.send(200, "application/json", output);
}

void handleSendMessage() {
    if (server.hasArg("user") && server.hasArg("msg")) {
        String user = server.arg("user");
        String msg  = server.arg("msg");
        sendLocalMessage(user, msg);
        server.send(200, "text/plain", "OK");
    } else {
        server.send(400, "text/plain", "Eksik parametre");
    }
}

void handleSetSleep() {
    if (server.hasArg("enabled")) {
        String val = server.arg("enabled");
        sleepModeEnabled = (val == "1" || val == "true");
        Serial.println(sleepModeEnabled ? "[MODE] Uyku modu AKTİF" : "[MODE] Sürekli çalışma modu AKTİF");
        server.send(200, "text/plain", "OK");
    } else {
        server.send(400, "text/plain", "Eksik parametre");
    }
}

void handleGetSleep() {
    JsonDocument doc;
    doc["sleepMode"] = sleepModeEnabled;
    String output;
    serializeJson(doc, output);
    server.send(200, "application/json", output);
}

// ==================== ACİL DURUM ENDPOINT'LERİ ====================

void handleEmergencyPage() {
    server.send(200, "text/html", emgHtmlPage);
}

void handleEmergencySend() {
    if (server.hasArg("c")) {
        int code = server.arg("c").toInt();
        if (code >= 1 && code <= 255) {
            sendLocalEmergency((uint8_t)code);
            server.send(200, "text/plain", "OK");
        } else {
            server.send(400, "text/plain", "Gecersiz kod (1-255)");
        }
    } else {
        server.send(400, "text/plain", "Eksik parametre: c");
    }
}

void handleNotFound() {
    server.sendHeader("Location", String("http://") + WiFi.softAPIP().toString(), true);
    server.send(302, "text/plain", "");
}

void setupWebRoutes() {
    server.on("/", handleRoot);
    server.on("/getMessages", handleGetMessages);
    server.on("/send", handleSendMessage);
    server.on("/setSleep", handleSetSleep);
    server.on("/getSleep", handleGetSleep);
    server.on("/getStats", handleGetStats);
    server.on("/emg", handleEmergencyPage);
    server.on("/api/emg", HTTP_POST, handleEmergencySend);
    server.onNotFound(handleNotFound);
    server.begin();
}
