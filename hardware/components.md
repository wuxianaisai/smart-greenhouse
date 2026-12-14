# Hardware Components

## 1. Overview

This document provides an inventory of the hardware components used in the Smart Greenhouse system.

It describes the purpose, key specifications, and role of each component in the greenhouse automation system.

The system is built around an ESP32 microcontroller and combines environmental monitoring, automated irrigation, cooling, and a web-based management interface.

## 2. Main Controller

### ESP32-WROOM-32 DevKit

**Quantity:** 1  
**Category:** Microcontroller / Main Controller

The ESP32-WROOM-32 DevKit is the central processing unit of the system. It manages sensors, controls relay modules, executes automation logic, and hosts the web interface.

**Key specifications:**

| Parameter | Specification |
|---|---|
| Processor | Dual-core Xtensa LX6 |
| Maximum clock frequency | 240 MHz |
| SRAM | 520 KB |
| Flash memory | 4 MB |
| Wireless connectivity | Wi-Fi 802.11 b/g/n, 2.4 GHz |
| Bluetooth | Bluetooth 4.2 / BLE |
| Operating voltage | 3.3V logic |

**Responsibilities:**
- Execute greenhouse automation logic.
- Collect environmental sensor readings.
- Control irrigation pumps and the cooling fan.
- Manage scheduled operations.
- Host the HTTP server and web interface.
- Store configuration and operational data.

## 3. Environmental Monitoring

### DHT22 Temperature and Humidity Sensor

**Quantity:** 1  
**Category:** Environmental Sensor

The DHT22 measures ambient temperature and relative humidity inside the greenhouse.

**Responsibilities:**
- Monitor greenhouse temperature.
- Measure relative humidity.
- Provide data for automatic cooling control.
- Display environmental readings in the web interface and on the LCD.

### DS3231 Real-Time Clock

**Quantity:** 1  
**Category:** Real-Time Clock Module

The DS3231 provides accurate timekeeping and maintains time independently of the ESP32's power state using its backup battery.

**Responsibilities:**
- Maintain the current date and time.
- Support scheduled irrigation operations.
- Provide timestamps for system events and watering history.

**Interface:** I2C

## 4. Display

### 16×2 I2C LCD

**Quantity:** 1  
**Category:** Display Module

The LCD provides a local overview of the greenhouse conditions without requiring access to the web interface.

**Responsibilities:**
- Display temperature.
- Display relative humidity.
- Show the last watering time.
- Provide basic system information.

**Interface:** I2C  
**I2C Address:** `0x27`

The LCD shares the I2C bus with the DS3231 module.

## 5. Irrigation System

### R385 Mini Diaphragm Pump

**Quantity:** 2  
**Category:** Water Pump

Two R385 diaphragm pumps are used to automate water circulation in the irrigation system.

One pump supplies water to the growing tray, while the other removes water during the drainage stage.

**Key specifications (per pump):**

| Parameter | Specification |
|---|---|
| Operating voltage | 6–12V DC |
| Current consumption | 0.5–1A |
| Power consumption | 3–12W |
| Maximum hydraulic head | 90–300 cm |
| Flow rate at 12V | 1.5–2 L/min |
| Maximum liquid temperature | 80°C |
| Pump dimensions | 46 × 40 × 91 mm |
| Hose outer diameter | 7–8.5 mm |
| Hose inner diameter | Approximately 6 mm |
| Materials | ABS, silicone, metal |
| Stated service life | More than 2,000 hours |

**Pump roles:**

| Pump | Function | GPIO |
|---|---|---|
| Water supply pump | Fills the growing tray | GPIO 27 |
| Drainage pump | Removes water from the tray | GPIO 13 |

The pumps operate through relay modules and are powered by a separate 12V DC power supply.

### Irrigation Tray

**Category:** Growing Equipment

The tray holds the growing medium and water during the irrigation cycle.

**Characteristics:**
- Passive drainage opening.
- Water is supplied by the filling pump.
- Water remains in the tray during the soaking stage.
- Excess water is removed by the drainage pump.

The system does not currently use a water-level sensor.

## 6. Cooling System

### 80×80×25 mm DC Cooling Fan

**Quantity:** 1  
**Category:** Cooling / Ventilation

A 12V two-wire DC fan is used to provide additional airflow and reduce the temperature inside the greenhouse.

**Known specifications:**

| Parameter | Specification |
|---|---|
| Dimensions | 80 × 80 × 25 mm |
| Operating voltage | 12V DC |
| Connection | 2-pin |
| Current consumption | Not yet confirmed |

**Responsibilities:**
- Provide active ventilation.
- Support automatic temperature regulation.
- Operate according to the configured cooling thresholds.

The fan is controlled through a relay module.

## 7. Switching and Control

### Relay Modules

**Quantity:** 2 modules  
**Category:** Electrical Switching

Relay modules allow the ESP32 to control the 12V pumps and cooling fan.

**Current configuration:**

| Relay Module | Channel | Connected Device | GPIO |
|---|---|---|---|
| Module 1 | 1 | Drainage pump | GPIO 13 |
| Module 2 | 1 | Cooling fan | GPIO 26 |
| Module 2 | 2 | Water supply pump | GPIO 27 |

**Relay control logic:**

The relay inputs use active-LOW logic:

```cpp
#define RELAY_ON LOW
#define RELAY_OFF HIGH
```

The exact relay model, contact ratings, and coil specifications should be added after verifying the physical modules.

## 8. Power Supply

### 5V AC-to-USB Power Adapter

**Quantity:** 1  
**Category:** Low-Voltage Power Supply

The adapter supplies power to the ESP32, relay modules, and peripheral electronics.

**Known specifications:**

| Parameter | Specification |
|---|---|
| AC input | 110–220V |
| Input frequency | 50/60Hz |
| DC output | 5V |
| Rated current | 2A |
| USB ports | 3 |

**Current distribution:**

| USB Port | Connected Devices |
|---|---|
| USB 1 | ESP32 DevKit |
| USB 2 | Relay modules |
| USB 3 | Peripheral electronics, including sensors, RTC, and LCD |

The stated 2A rating should be treated as the adapter's total output capacity unless the manufacturer confirms otherwise.

### 12V DC Power Supply

**Quantity:** 1  
**Category:** Actuator Power Supply

A separate 12V DC power supply powers the irrigation pumps and cooling fan.

**Known specifications:**

| Parameter | Specification |
|---|---|
| Output voltage | 12V DC |
| Rated current | 2A |
| Rated power | 24W |

**Connected devices:**
- Water supply pump.
- Drainage pump.
- Cooling fan.

The combined current consumption must be verified before operating all three devices simultaneously. Each pump can draw up to approximately 1A, while the fan's current consumption has not yet been confirmed.

## 9. Component Summary

| Component | Quantity | Main Function |
|---|---:|---|
| ESP32-WROOM-32 DevKit | 1 | Main controller |
| DHT22 | 1 | Temperature and humidity monitoring |
| DS3231 | 1 | Real-time clock |
| 16×2 I2C LCD | 1 | Local status display |
| R385 diaphragm pump | 2 | Water supply and drainage |
| 80×80×25 mm DC fan | 1 | Cooling and ventilation |
| Relay modules | 2 | Actuator switching |
| 5V USB adapter | 1 | Controller and peripheral power |
| 12V DC power supply | 1 | Pump and fan power |
| Growing tray | 1 or more | Microgreens cultivation |

## 10. Specifications to Verify

The following details should be confirmed from the physical components before the documentation is considered complete:

- Exact DHT22 GPIO connection.
- ESP32 I2C SDA and SCL pin assignments.
- Exact relay module models and electrical ratings.
- Fan rated current.
- Whether the 5V adapter's 2A rating applies to all USB ports combined.
- Whether the 12V power supply can handle actuator startup current and simultaneous operation.
- Exact power supply models and manufacturer specifications.

## 11. Notes

This inventory describes the current hardware configuration. Components may be replaced or upgraded as the greenhouse system evolves.

Electrical ratings and wiring should be verified against the actual hardware before installation or operation. Software protection mechanisms do not replace appropriate fuses, correctly rated switching components, and independent electrical safety measures.