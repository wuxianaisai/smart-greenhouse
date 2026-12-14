# System Architecture

## 1. Overview

Smart Greenhouse is an ESP32-based automation system designed to manage the growing environment for microgreens.

The system combines hardware control, environmental monitoring, automated irrigation, climate management, persistent state storage, and a web-based management interface.

The ESP32 acts as the central controller, coordinating connected sensors and actuators while exposing an HTTP interface for monitoring and configuration.

## 2. High-Level Architecture

The system consists of the following logical components:

- **Main Controller** — coordinates system operations and executes the main control loop.
- **Web Server** — handles HTTP requests and provides the management interface.
- **Watering Controller** — manages irrigation cycles and preventive drainage.
- **Climate Controller** — monitors environmental conditions and controls the cooling system.
- **Sensor Manager** — reads and validates environmental sensor data.
- **Persistent Storage** — stores configuration, irrigation state, and historical information.
- **RTC Module** — provides real-time clock functionality for scheduled operations.
- **Hardware Layer** — interfaces with pumps, relays, sensors, display, and other connected devices.

## 3. Architecture Diagram

```mermaid
flowchart TD
    U[User] <-->|HTTP| W[Web Interface]
    W <-->|HTTP Requests| S[ESP32 Web Server]

    S --> M[Main Controller]

    M --> WC[Watering Controller]
    M --> CC[Climate Controller]
    M --> SM[Sensor Manager]
    M --> PS[Persistent Storage]
    M --> RTC[RTC Module]

    WC --> R[Relay Module]
    CC --> R

    R --> P[Water Pumps]
    R --> C[Cooling System]

    SM --> DHT[DHT22 Sensor]
    M --> LCD[16x2 LCD Display]
    RTC --> DS[DS3231]
```

## 4. Main Components

### 4.1 Main Controller

The main controller coordinates the operation of all system components.

Its responsibilities include:

- Processing incoming HTTP requests.
- Updating sensor readings.
- Executing watering and climate control logic.
- Checking scheduled operations.
- Updating the LCD display.
- Monitoring system safety conditions.

The main control loop continuously executes these operations.

### 4.2 Web Server and Interface

The ESP32 hosts a web-based management interface accessible through a connected device.

The interface provides:

- Environmental monitoring.
- Irrigation control and configuration.
- Tray and growing cycle management.
- Climate settings.
- System status and maintenance controls.
- Historical data and statistics.

The web server exposes HTTP endpoints that allow the interface to communicate with the controller.

### 4.3 Watering Controller

The watering controller manages the irrigation process through a state-based execution model.

The normal irrigation cycle consists of three sequential stages:

1. **Filling** — activates the water supply pump.
2. **Soaking** — allows water to remain in the growing tray.
3. **Draining** — activates the drainage pump.

After the draining stage completes, the system returns to the idle state.

Preventive drainage is implemented as a separate maintenance operation and does not form part of the normal irrigation cycle.

### 4.4 Climate Controller

The climate controller monitors temperature and humidity using the DHT22 sensor.

It controls the cooling system according to configurable environmental thresholds.

Automatic control uses hysteresis to prevent excessive switching when sensor readings fluctuate around a threshold.

Manual control is also available through the management interface.

### 4.5 Sensor Manager

The sensor manager handles environmental data acquisition and validation.

Its responsibilities include:

- Reading temperature and humidity.
- Checking whether measurements are within valid physical ranges.
- Detecting suspicious changes in sensor readings.
- Providing validated measurements to other system components.

### 4.6 Persistent Storage

LittleFS is used for local file storage, including growing data, tray information, history, and event records.

The Preferences storage system preserves critical operational state and recovery information across device restarts.

### 4.7 Real-Time Clock

The DS3231 real-time clock provides date and time information independently of the ESP32's power cycle.

It is used for scheduled irrigation and preventive maintenance operations.

### 4.8 Hardware Interface

The hardware interface connects the ESP32 to external devices through GPIO and I2C interfaces.

Connected hardware includes:

- ESP32 microcontroller.
- DHT22 temperature and humidity sensor.
- DS3231 real-time clock.
- 16x2 I2C LCD.
- Relay modules.
- Water supply pump.
- Drainage pump.
- Cooling fan.

## 5. Runtime Operation

The system follows a continuous execution loop:

1. Reset the watchdog timer.
2. Process incoming HTTP requests.
3. Read and validate sensor measurements.
4. Update automatic climate control.
5. Update the irrigation state machine.
6. Check scheduled irrigation operations.
7. Check preventive drainage schedules.
8. Refresh the LCD display.

Time-sensitive operations are handled using non-blocking timing logic wherever applicable.

## 6. Fault Handling and Recovery

The system implements safety mechanisms to reduce the risk of uncontrolled hardware operation.

These include:

- Maximum pump operating time.
- Persistent tracking of active operations.
- Recovery logic after unexpected power loss.
- Limited recovery attempts.
- Recovery fault lockout.
- Manual recovery reset.
- Prevention of unintended automatic restarts after manual intervention.

The recovery procedure considers the interrupted operation before deciding whether it can safely resume or requires a controlled drainage procedure.

## 7. Design Principles

The system is designed around the following principles:

- **Reliability** — protect hardware against unexpected operating conditions.
- **Persistence** — preserve critical operational information across restarts.
- **Automation** — minimize the need for manual intervention.
- **Configurability** — allow operating parameters to be adjusted.
- **Maintainability** — keep hardware control and operational logic conceptually separated.
- **Observability** — provide system status and historical information through the web interface.

## 8. Technology Stack

| Component | Technology |
|---|---|
| Microcontroller | ESP32 |
| Firmware | C++ / Arduino Framework |
| Web Server | ESP32 HTTP Server |
| Filesystem | LittleFS |
| Persistent State | Preferences |
| Environmental Sensor | DHT22 |
| Real-Time Clock | DS3231 |
| Display | 16x2 I2C LCD |
| Hardware Control | GPIO / Relay Modules |
| Communication | HTTP / Wi-Fi |

## 9. Project Status

The architecture and functionality described in this document represent the implemented system design. Individual features and hardware integrations should be validated on the physical device before being considered production-ready.