#ifndef WEB_SERVER_H
#define WEB_SERVER_H

#include "config.h"
#include <WebServer.h>
#include <DNSServer.h>

// ==================== GLOBAL SUNUCU NESNELERİ ====================
extern DNSServer dnsServer;
extern WebServer server;

// ==================== WEB SUNUCU ROTALARI ====================

void handleRoot();
void handleGetMessages();
void handleGetStats();
void handleSendMessage();
void handleSetSleep();
void handleGetSleep();
void handleNotFound();
void handleEmergencyPage();
void handleEmergencySend();

/**
 * Tüm web sunucu rotalarını kayıt eder.
 */
void setupWebRoutes();

#endif // WEB_SERVER_H
