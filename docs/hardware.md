# Hardware Documentation

## 1. Overview

Smart Greenhouse is built around an ESP32-WROOM-32 development board connected to environmental sensors, relay modules, water pumps, a cooling fan, and an LCD display.

The hardware is designed to automate bottom watering, monitor environmental conditions, and regulate the growing environment for microgreens.

The system uses two separate power sources:

- A 5V USB power adapter for the ESP32, relay modules, and peripheral electronics.
- A 12V DC power supply for the water pumps and cooling fan.

## 2. Hardware Components

### 2.1 Main Controller

**ESP32-WROOM-32 DevKit**

The ESP32 serves as the central controller of the greenhouse.

Specifications:

| Parameter | Value |
|---|---|
| Microcontroller | ESP32-WROOM-32 |
| CPU | Dual-core Xtensa LX6 |
| Maximum Clock Frequency | 240 MHz |
| SRAM | 520 KB |
| Flash Memory | 4 MB |
| Wi-Fi | IEEE 802.11 b/g/n, 2.4 GHz |
| Bluetooth | Bluetooth 4.2 / BLE |

The board provides wireless connectivity, GPIO control, sensor communication, and local web server functionality.

### 2.2 Environmental Sensor

**DHT22 Temperature and Humidity Sensor**

Used to monitor the temperature and relative humidity inside the growing environment.

The measurements are processed by the ESP32 and used by the climate control system.

### 2.3 Real-Time Clock

**DS3231 RTC Module**

Provides date and time information for scheduled irrigation and preventive maintenance operations.

The module maintains time independently of the ESP32's power state using its backup battery.

### 2.4 LCD Display

**16x2 I2C LCD**

Provides local information about the greenhouse, including temperature, humidity, and the last watering time.

| Parameter | Value |
|---|---|
| Display | 16 characters × 2 lines |
| Interface | I2C |
| I2C Address | `0x27` |

### 2.5 Relay Modules

Two relay modules are used to control the three actuators:

- Drainage pump.
- Cooling fan.
- Water supply pump.

The firmware uses active-low relay logic:

```cpp
#define RELAY_ON  LOW
#define RELAY_OFF HIGH
```

The relay module inputs are controlled by the ESP32 GPIO pins.

### 2.6 Water Pumps

**2 × R385 Mini Diaphragm Pumps**

The R385 pumps are used for water supply and drainage.

Specifications:

| Parameter | Value |
|---|---|
| Pump Type | Diaphragm / Membrane |
| Operating Voltage | 6–12V DC |
| Operating Current | 0.5–1A |
| Power Consumption | 3–12W |
| Hydraulic Head | 90–300 cm |
| Flow Rate at 12V | 1.5–2 L/min |
| Maximum Liquid Temperature | 80°C |
| Dimensions | 46 × 40 × 91 mm |
| Hose Connection Outer Diameter | 7–8.5 mm |
| Hose Cross-Section | 6 mm |
| Stated Service Life | Over 2,000 hours |

The pumps are designed for transferring water and other suitable low-viscosity liquids.

One pump is assigned to filling the growing tray, while the other is used to remove excess water.

Actual flow rate and pumping performance depend on installation conditions, hose length, and hydraulic resistance.

### 2.7 Cooling Fan

**80 × 80 × 25 mm DC Cooling Fan**

Used to regulate the temperature and air circulation inside the growing environment.

| Parameter | Value |
|---|---|
| Type | Axial Cooling Fan |
| Dimensions | 80 × 80 × 25 mm |
| Operating Voltage | 12V DC |
| Connector | 2-pin |

## 3. Power Distribution

The system uses two independent power sources to supply the control electronics and actuators.

### 3.1 5V Power Supply

**AC-to-USB Power Adapter**

| Parameter | Value |
|---|---|
| AC Input Voltage | 110–220V AC |
| Input Frequency | 50/60 Hz |
| DC Output Voltage | 5V |
| Rated Output Current | 2A |
| USB Ports | 3 |

The three USB outputs are assigned as follows:

| USB Output | Connected Equipment |
|---|---|
| USB 1 | ESP32 development board |
| USB 2 | Relay modules |
| USB 3 | Peripheral electronics, including sensors, RTC module, and LCD |

The adapter's stated 2A output rating should be treated as the total available current unless the manufacturer specifies otherwise for individual ports.

### 3.2 12V Power Supply

A separate 12V DC power supply powers all high-current actuators:

| Connected Equipment | Operating Voltage |
|---|---|
| Water Supply Pump | 12V DC |
| Drainage Pump | 12V DC |
| Cooling Fan | 12V DC |

The actuators are switched through relay contacts controlled by the ESP32.

The 12V supply is electrically separate from the 5V USB power distribution on the load side.

The exact output current and power ratings of the 12V power supply should be documented once verified.

### 3.3 Power Distribution Overview

```mermaid
flowchart TD
    AC[110-220V AC Input] --> USB[5V USB Power Adapter]

    USB --> E[USB 1: ESP32]
    USB --> R[USB 2: Relay Modules]
    USB --> P[USB 3: Peripheral Electronics]

    E --> C[System Controller]
    P --> S[Sensors, RTC and LCD]

    C --> R

    V[12V DC Power Supply] --> RL[Relay Switching Contacts]

    RL --> WP[Water Supply Pump]
    RL --> DP[Drainage Pump]
    RL --> FAN[Cooling Fan]
```

**Electrical safety considerations:**

- Keep AC mains wiring isolated from low-voltage control electronics.
- Do not connect the 12V actuator supply directly to ESP32 GPIO pins.
- Verify relay contact ratings against the voltage and current requirements of the actuators.
- Verify the relay input voltage compatibility with ESP32 GPIO signals.
- Ensure that the power supplies have sufficient current capacity for their connected loads.
- Protect electronics and electrical connections from water, humidity, and condensation.
- Use appropriate fuses and electrical protection.

## 4. GPIO Configuration

The following GPIO assignments are used by the current firmware.

| ESP32 GPIO | Connected Device | Function |
|---|---|---|
| GPIO 13 | Relay Module 1 | Drainage pump |
| GPIO 26 | Relay Module 2, IN1 | Cooling fan |
| GPIO 27 | Relay Module 2, IN2 | Water supply pump |

### Relay Logic

The firmware uses active-low relay control:

- `LOW` activates the relay.
- `HIGH` deactivates the relay.

The three actuators are controlled independently through their assigned relay channels.

## 5. Communication Interfaces

### 5.1 GPIO

GPIO pins provide digital control signals for the relay modules.

The ESP32 uses these outputs to activate and deactivate the connected actuators.

### 5.2 I2C

The I2C bus connects the DS3231 real-time clock and the 16x2 LCD display.

The LCD currently uses the I2C address `0x27`.

### 5.3 Sensor Interface

The DHT22 communicates with the ESP32 through a digital data connection.

Its measurements are used by the climate control system.

## 6. Irrigation Hardware

The irrigation system implements bottom watering using two diaphragm pumps.

The operating sequence is:

1. The water supply pump fills the growing tray.
2. Water remains in the tray during the soaking stage.
3. The drainage pump removes excess water.

The growing tray also has a passive drainage opening.

The current hardware configuration does not include a water-level sensor. Pump operation is therefore controlled using configured time intervals rather than direct water-level feedback.

## 7. Physical Installation

The ESP32 and relay modules should be installed in a protected enclosure away from direct water exposure.

The power supplies and electrical connections should be positioned to minimize exposure to humidity and condensation.

The pumps should be installed with suitable tubing and secure connections.

The cooling fan should be positioned to provide airflow through the growing area.

## 8. Hardware Configuration Summary

| Component | Configuration |
|---|---|
| Main Controller | ESP32-WROOM-32 DevKit |
| Environmental Sensor | DHT22 |
| Real-Time Clock | DS3231 |
| Display | 16x2 I2C LCD |
| LCD I2C Address | `0x27` |
| Relay Modules | 2 |
| Water Supply Pump | R385, 12V DC |
| Drainage Pump | R385, 12V DC |
| Cooling Fan | 80 × 80 × 25 mm, 12V DC |
| 5V Power Source | 110–220V AC to 5V USB adapter |
| 5V Adapter Output | 2A, 3 USB ports |
| Actuator Power Source | 12V DC |
| Drainage Pump GPIO | GPIO 13 |
| Cooling Fan GPIO | GPIO 26 |
| Water Supply Pump GPIO | GPIO 27 |
| Relay Activation | Active LOW |
| Water-Level Sensor | Not installed |

## 9. Future Hardware Improvements

Potential hardware improvements include:

- Water-level monitoring.
- Additional environmental sensors.
- Independent irrigation zones.
- Pump current monitoring.
- Hardware emergency shutdown.
- Expanded actuator control.
- Improved enclosure and cable management.

These improvements are not part of the current hardware configuration.