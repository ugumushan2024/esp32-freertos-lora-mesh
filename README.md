# ESP32-S3 FreeRTOS LoRa Mesh Chat

![Platform](https://img.shields.io/badge/Platform-ESP32--S3-0071C5?style=flat-square&logo=espressif&logoColor=white)
![Framework](https://img.shields.io/badge/Framework-Arduino%20%2F%20ESP--IDF-00979D?style=flat-square&logo=arduino&logoColor=white)
![RTOS](https://img.shields.io/badge/RTOS-FreeRTOS%20Dual--Core-E65100?style=flat-square)
![Build](https://img.shields.io/badge/Build-PlatformIO-FF7F00?style=flat-square&logo=platformio&logoColor=white)
![License](https://img.shields.io/badge/License-GPLv3-2E7D32?style=flat-square)

A decentralized, off-grid **LoRa Mesh Messaging System** built on **ESP32-S3** and **Ebyte LoRa UART** transceivers, engineered for disaster and emergency communications when cellular networks and internet infrastructure are unavailable.

Every node operates simultaneously as a **messaging endpoint** and a **multi-hop relay**, providing two independent user interfaces:
* **WiFi Captive Portal:** Connect any smartphone or laptop to the node's local WiFi Access Point for real-time web chat and REST API telemetry.
* **Standalone Hardware UI:** Operate completely without a smartphone via a **128×64 I2C OLED** and **4 physical buttons** for menu navigation, message viewing, and rapid emergency broadcasts.

---

## Table of Contents
- [System Architecture](#system-architecture)
- [FreeRTOS Concurrency Model](#freertos-concurrency-model)
- [Engineering Design Decisions](#engineering-design-decisions)
- [Mesh v3 Protocol Specification](#mesh-v3-protocol-specification)
- [Hardware & Pinout](#hardware--pinout)
- [Hardware & UI Preview](#hardware--ui-preview)
- [Repository Structure](#repository-structure)
- [Build & Multi-Node Setup](#build--multi-node-setup)
- [Limitations & Security Considerations](#limitations--security-considerations)
- [License](#license)

---

## System Architecture

The firmware partitions real-time RF networking and user-facing services across the ESP32-S3's dual cores to guarantee deterministic packet handling without UI blocking:

```mermaid
graph TD
    subgraph Core0["Core 0 — RF & Mesh Networking (loraRxTask)"]
        UART["ESP-IDF Native UART2 Driver (ISR)"] --> PARSER["Zero-Alloc State Machine Parser"]
        PARSER --> MESH["Mesh Engine<br/>TTL / Dedup / Relay"]
        MESH --> ACK["FreeRTOS Software Timers<br/>Non-Blocking ACK"]
        AUX["AUX Pin Hardware ISR"] --> SIGNAL["Software Link Activity Estimator"]
    end

    subgraph Shared["Thread-Safe IPC & Memory"]
        MUTEX["xUartTxMutex & FreeRTOS Queues"]
        PSRAM["8MB OPI PSRAM<br/>Circular Chat History (2,000 Msgs)"]
    end

    subgraph Core1["Core 1 — User Interfaces"]
        WEB["webTask: WiFi AP + DNS Captive Portal + REST API"]
        DISP["displayTask (Prio 0): U8g2 OLED + 4-Button FSM"]
    end

    WEB <--> MUTEX
    DISP <--> MUTEX
    MUTEX <--> MESH
    MESH <--> PSRAM
    WEB <--> PSRAM
```

---

## FreeRTOS Concurrency Model

| Core | Task / Mechanism | Priority | Responsibility |
| :---: | :--- | :---: | :--- |
| **Core 0** | `loraRxTask` | High | ESP-IDF native `UART_NUM_2` ISR reception, state-machine framing, TTL relay, 30-entry deduplication, and packet dispatch. |
| **Core 0** | `ackTimeoutCallback` | Timer Svc | Independent FreeRTOS Software Timers per outgoing message (`3000 ms` timeout, up to `3` retries, `10` concurrent pending slots). |
| **Core 0** | `AUX Pin ISR` | Hardware | Monitors Ebyte `AUX` pin busy/ready transitions for software-level link activity estimation. |
| **Core 1** | `webTask` | Medium | Hosts WiFi Access Point, DNS Captive Portal redirection, and REST API endpoints. |
| **Core 1** | `displayTask` | `0` (Lowest) | Drives the 128×64 U8g2 OLED (`8 KB` stack, `20 ms` tick) and 4-button debounced FSM without preempting RF or Web tasks. |

---

## Engineering Design Decisions

* **Zero-Allocation Packet Validation:** Incoming UART streams are validated by a finite state machine on raw `const char*` buffers before constructing `String` objects, preventing heap spikes from corrupted RF noise.
* **PSRAM Circular Chat History:** Up to **2,000 messages (~600 KB)** (`32B` user, `256B` text, `8B` node ID) are stored in a bounded circular buffer inside the ESP32-S3's **8 MB OPI PSRAM**, eliminating heap fragmentation during long-term operation.
* **Non-Blocking ACK Timers:** Traditional `millis()` polling is replaced with per-message **FreeRTOS Software Timers**. Incoming `ACK` packets immediately stop and delete their corresponding timer while the node continues relaying traffic.
* **Bandwidth-Optimized Emergency Alerts (`EMG`):** 15 predefined alerts across 3 categories (*Health, Assistance, Danger*) are transmitted as compact numeric IDs and resolved via a Flash-resident `PROGMEM` lookup table to maximize air-time efficiency.
* **AUX-Based Link Activity Estimation:** Hardware interrupts measure Ebyte `AUX` busy pulse durations to estimate link activity (`estimateSignalQuality`). *Note: AUX timing is a software-level link activity indicator, not a direct hardware RSSI measurement.*
* **Standalone Hardware Fallback:** 4 tactile buttons (Active-LOW, `INPUT_PULLUP`, `50 ms` software debounce) and an OLED display with inverted-screen emergency notifications ensure full usability even when smartphones are unavailable.

---

## Mesh v3 Protocol Specification

All packets use pipe-delimited (`|`) ASCII framing terminated by `\n` (max `300 bytes`, `1024-byte` UART RX/ring buffers, `Default TTL = 3`), validated by exact separator counts prior to parsing:

| Packet Type | Wire Format | Separators | Description |
| :--- | :--- | :---: | :--- |
| **Standard (`MESH`)** | `MESH\|originId\|seq\|ttl\|hopCount\|timestamp\|user\|msg\n` | `7` | Multi-hop chat message (`ttl` decremented per relay). |
| **Emergency (`EMG`)** | `EMG\|originId\|seq\|ttl\|hopCount\|timestamp\|code\n` | `6` | Compact emergency broadcast mapped to 15 `PROGMEM` templates. |
| **Acknowledge (`ACK`)** | `ACK\|originId\|seq\|ackFromId\|ackTimestamp\n` | `4` | Delivery confirmation; clears the pending retry timer on the origin node. |

**Example Frames:**
```text
MESH|A|0012|3|0|123456|Alice|Sector 4 clear, requesting water.
EMG|A|0013|3|0|124100|1
ACK|A|0012|B|123789
```

**Packet Processing Pipeline:**
```mermaid
flowchart LR
    A["UART2 ISR"] --> B["State Machine<br/>Framing"]
    B --> C{"Valid<br/>Separators?"}
    C -->|No| D["Discard"]
    C -->|Yes| E["Deduplication<br/>(30-Entry Cache)"]
    E -->|Seen| D
    E -->|New| F["Store in PSRAM<br/>+ Send ACK"]
    F --> G["Relay if TTL > 0"]
```

---

## Hardware & Pinout

**Target Board:** `ESP32-S3-DevKitC-1` (`16 MB` QIO Flash / `8 MB` OPI PSRAM, `default_16MB.csv`)  
**RF Transceiver:** Ebyte E32 / E220 UART Series  
**Display:** 128×64 I2C OLED (`SSD1306` default; enable `#define OLED_USE_SH1106` for SH1106)

| Peripheral | Signal | ESP32-S3 GPIO | Notes |
| :--- | :--- | :---: | :--- |
| **Ebyte LoRa** | `M0` / `M1` | `GPIO 4` / `GPIO 5` | Operating mode control |
| **Ebyte LoRa** | `AUX` | `GPIO 6` | Hardware ISR for busy/ready tracking |
| **Ebyte LoRa** | `RX2` / `TX2` | `GPIO 16` / `GPIO 17` | ESP-IDF `UART_NUM_2` @ `9600 baud` |
| **OLED Display** | `SDA` / `SCL` | `GPIO 1` / `GPIO 2` | I2C (`0x3C`), 128×64 |
| **Hardware UI** | `LEFT` / `RIGHT` | `GPIO 40` / `GPIO 41` | Active-LOW (`INPUT_PULLUP`), `50 ms` debounce |
| **Hardware UI** | `OK` / `CANCEL` | `GPIO 42` / `GPIO 43` | Active-LOW (`INPUT_PULLUP`), `50 ms` debounce |

---

## Hardware & UI Preview

| Hardware Prototype | Captive Portal Web UI |
| :---: | :---: |
| ![Hardware Node](docs/images/hardware_node.jpg) | ![Captive Portal UI](docs/images/captive_portal_ui.png) |

---

## Repository Structure

```text
esp32-freertos-lora-mesh/
├── include/
│   ├── config.h           # Pinouts, UART/PSRAM/OLED/Button & protocol constants
│   ├── mesh_protocol.h    # Mesh v3, ACK timers, deduplication & PROGMEM EMG API
│   ├── lora_utils.h       # ESP-IDF UART driver, AUX ISR & state-machine parser
│   ├── chat_history.h     # PSRAM circular buffer definitions
│   ├── display_manager.h  # U8g2 OLED & 4-button FSM definitions
│   ├── web_server.h       # WiFi AP, Captive Portal & REST API endpoints
│   └── web_page.h         # Embedded HTML/CSS/JS frontend
├── src/                   # Core firmware implementations
├── docs/images/           # Hardware photos and UI screenshots
├── platformio.ini         # ESP32-S3 (16MB Flash / OPI PSRAM) build config
└── LICENSE                # GNU GPLv3
```

---

## Build & Multi-Node Setup

1. Install **VS Code** with the **PlatformIO IDE** extension (`ArduinoJson ^7.2.2` and `U8g2 ^2.35.30` are resolved automatically).
2. Clone the repository:
   ```bash
   git clone [https://github.com/ugumushan2024/esp32-freertos-lora-mesh.git](https://github.com/ugumushan2024/esp32-freertos-lora-mesh.git)
   cd esp32-freertos-lora-mesh
   ```
3. Assign a unique `DEVICE_ID` and `WIFI_SSID` in `include/config.h` for each node (ensure all Ebyte modules share identical RF frequency and air data rate):
   ```cpp
   // Node 1: DEVICE_ID = "A", WIFI_SSID = "LoRa_Chat_A"
   // Node 2: DEVICE_ID = "B", WIFI_SSID = "LoRa_Chat_B"
   // Node 3: DEVICE_ID = "C", WIFI_SSID = "LoRa_Chat_C"
   #define DEVICE_ID "A"
   ```
4. Build, flash, and monitor:
   ```bash
   pio run --target upload
   pio device monitor -b 115200
   ```
5. Connect any phone or laptop to `LoRa_Chat_A` — the **Captive Portal** launches automatically.

```mermaid
graph LR
    A["Node A<br/>Origin"] <-->|"LoRa"| B["Node B<br/>Relay"]
    B <-->|"LoRa"| C["Node C<br/>Destination"]
```

---

## Limitations & Security Considerations

* **Unencrypted Protocol:** Mesh v3 uses plaintext ASCII framing without end-to-end encryption or cryptographic authentication. Future iterations targeting sensitive deployments should add payload encryption (e.g., AES-GCM), message authentication, and REST API access control.
* **RF & Regulatory Constraints:** Communication range and delivery reliability depend on antenna tuning, line-of-sight, and local ISM band duty-cycle regulations.
* **Experimental Status:** This project is an experimental embedded networking platform and is **not** a certified emergency communication system.

---

## License

This project is licensed under the **GNU General Public License v3.0 (GPLv3)** — see the [LICENSE](LICENSE) file for details.