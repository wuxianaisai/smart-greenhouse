# Smart Greenhouse

**An ESP32-based greenhouse automation system for microgreens cultivation.**

Smart Greenhouse is an embedded IoT project designed to automate essential growing processes, including irrigation, drainage, environmental monitoring, and temperature regulation.

The system combines ESP32 firmware, physical automation hardware, sensor monitoring, and a web-based management interface into a unified solution.

\<p align="center">   \<img src="docs/images/hardware/greenhouse-overview\.jpg" alt="Smart Greenhouse prototype" width="85%"> \</p>

---

## Overview

The project aims to reduce manual intervention in microgreens cultivation by automating routine operations and providing centralized control over the growing environment.

The system consists of three main parts:

- **Embedded Controller** — an ESP32-based controller responsible for automation logic, sensor readings, and hardware control.
- **Irrigation System** — two independent pumps responsible for water supply and drainage.
- **Web Interface** — a browser-based dashboard for monitoring environmental conditions, managing irrigation, and configuring system parameters.

## Key Features

- Automated irrigation with a multi-stage watering cycle.
- Separate water supply and drainage pumps.
- Configurable watering schedules.
- Preventive drainage operations.
- Automatic temperature-based cooling control.
- Temperature and humidity monitoring.
- Real-time clock integration for scheduled operations.
- Local web-based management interface.
- Persistent configuration and operational state storage.
- Recovery mechanisms for interrupted operations and power loss.
- Local LCD status display.

## Hardware

The physical prototype uses an ESP32 controller and dedicated enclosures for electronics and water-handling components.

### Greenhouse Overview



### Electronics Enclosure

The electronics enclosure contains the ESP32 controller, relay modules, environmental monitoring components, and supporting circuitry.



### Pump Enclosure

The pump enclosure contains two R385 diaphragm pumps: one for supplying water and another for draining the growing tray.



### Main Components

| Component               | Purpose                             |
| ----------------------- | ----------------------------------- |
| ESP32-WROOM-32 DevKit   | Main controller                     |
| DHT22                   | Temperature and humidity monitoring |
| DS3231                  | Real-time clock                     |
| 16×2 I2C LCD            | Local status display                |
| R385 diaphragm pumps ×2 | Water supply and drainage           |
| 12V DC fan              | Cooling and ventilation             |
| Relay modules           | Electrical switching                |
| 5V power adapter        | Controller and peripheral power     |
| 12V power supply        | Pumps and fan power                 |

See [Components](hardware/components.md) and [Hardware Documentation](docs/hardware.md) for more details.

## System Architecture

The ESP32 acts as the central controller, coordinating sensors, actuators, persistent storage, and the web interface.

```mermaid
flowchart TD
    User[User] <-->|HTTP| UI[Web Interface]
    UI <-->|HTTP Requests| ESP[ESP32 Controller]

    ESP --> Water[Watering Control]
    ESP --> Climate[Climate Control]
    ESP --> Sensors[Sensor Monitoring]
    ESP --> Storage[Persistent Storage]
    ESP --> RTC[DS3231 RTC]

    Sensors --> DHT[DHT22]
    Water --> Relays[Relay Modules]
    Climate --> Relays

    Relays --> P1[Water Supply Pump]
    Relays --> P2[Drainage Pump]
    Relays --> Fan[Cooling Fan]

    ESP --> LCD[16x2 LCD]
```

The diagram represents the logical architecture of the system.

For detailed information, see [Architecture Documentation](docs/architecture.md).

## Irrigation System

The irrigation controller uses a three-stage watering sequence:

1. **Filling** — the water supply pump fills the growing tray.
2. **Soaking** — the pumps remain inactive while water is available to the growing medium.
3. **Draining** — the drainage pump removes water from the tray.

After the cycle is completed, the system returns to its idle state.

Preventive drainage is implemented as a separate maintenance operation rather than an additional stage of the normal watering cycle.

See [Watering System](docs/watering-system.md) for implementation details.

## Climate Control

The DHT22 sensor continuously provides temperature and humidity readings.

The controller uses environmental readings to manage the cooling fan according to configured temperature thresholds.

The DS3231 real-time clock provides timekeeping for scheduled operations.

## Safety and Recovery

The firmware includes software-level protection mechanisms designed to reduce the risk of uncontrolled actuator operation.

These include:

- Maximum pump operating time.
- Persistent operational state.
- Power-loss recovery procedures.
- Controlled drainage after interrupted operations.
- Recovery attempt limits and fault lockout.
- Sensor reading validation.

See [Safety and Recovery](docs/safety-and-recovery.md) for details.

## Technology Stack

| Area                     | Technologies           |
| ------------------------ | ---------------------- |
| Microcontroller          | ESP32-WROOM-32         |
| Firmware                 | C++, Arduino Framework |
| Connectivity             | Wi-Fi                  |
| Web Server               | ESP32 HTTP Server      |
| Frontend                 | HTML, CSS, JavaScript  |
| Filesystem               | LittleFS               |
| Persistent Settings      | ESP32 Preferences      |
| Environmental Monitoring | DHT22                  |
| Real-Time Clock          | DS3231                 |
| Display                  | 16×2 I2C LCD           |

## Repository Structure

```text
smart-greenhouse/
├── firmware/
│   ├── SmartGreenhouse.ino
│   ├── config.example.h
│   └── README.md
│
├── hardware/
│   ├── wiring/
│   └── components.md
│
├── docs/
│   ├── architecture.md
│   ├── hardware.md
│   ├── watering-system.md
│   ├── safety-and-recovery.md
│   └── images/
│       └── hardware/
│
├── README.md
├── LICENSE
└── .gitignore
```

## Documentation

| Document                                           | Description                                       |
| -------------------------------------------------- | ------------------------------------------------- |
| [Architecture](docs/architecture.md)               | System architecture and software responsibilities |
| [Hardware](docs/hardware.md)                       | Hardware configuration and connections            |
| [Components](hardware/components.md)               | Component inventory and specifications            |
| [Watering System](docs/watering-system.md)         | Irrigation logic and state machine                |
| [Safety and Recovery](docs/safety-and-recovery.md) | Protection mechanisms and recovery procedures     |
| [Wiring](hardware/wiring/)                         | Electrical wiring diagrams                        |

## Project Status

Smart Greenhouse is an evolving engineering project.

The current implementation focuses on embedded control, irrigation automation, environmental monitoring, and web-based management.

Further development includes hardware validation, refinement of electrical protection, improvements to the control interface, and expansion of automation capabilities.

## License

This project is distributed under the license specified in the repository's `LICENSE` file.
