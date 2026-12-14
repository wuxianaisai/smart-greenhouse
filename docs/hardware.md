# Hardware Documentation

## 1. Overview

Smart Greenhouse is built around an ESP32 microcontroller connected to environmental sensors, relay modules, water pumps, a cooling system, and an LCD display.

The hardware provides automated irrigation, environmental monitoring, and climate control for a microgreens growing environment.

## 2. Hardware Components

| Component | Purpose |
|---|---|
| ESP32 | Main system controller |
| DHT22 | Temperature and humidity monitoring |
| DS3231 | Real-time clock |
| 16x2 I2C LCD | Local system status display |
| Relay Module 1 | Drainage pump control |
| Relay Module 2 | Cooling and water supply pump control |
| Water Supply Pump | Fills the growing tray |
| Drainage Pump | Removes excess water from the tray |
| Cooling Fan | Regulates the growing environment |

## 3. GPIO Configuration

The following GPIO assignments are used by the current firmware.

| GPIO | Component | Function |
|---|---|---|
| GPIO 13 | Relay Module 1 | Drainage pump |
| GPIO 26 | Relay Module 2, IN1 | Cooling fan |
| GPIO 27 | Relay Module 2, IN2 | Water supply pump |

### Relay Configuration

The firmware uses active-low relay logic:

```cpp
#define RELAY_ON  LOW
#define RELAY_OFF HIGH
```

This means:

- `LOW` activates the relay.
- `HIGH` deactivates the relay.

The relay outputs are controlled independently by the firmware.

## 4. Communication Interfaces

### GPIO

GPIO pins are used to control the relay modules.

The ESP32 activates or deactivates the connected equipment according to the watering and climate control logic.

### I2C

The I2C bus is used by the DS3231 real-time clock and the 16x2 LCD display.

The LCD currently uses the I2C address `0x27`.

### Sensor Interface

The DHT22 provides temperature and relative humidity measurements to the ESP32.

## 5. Irrigation Hardware

The irrigation system uses two pumps to implement bottom watering.

The operating sequence is:

1. The water supply pump fills the growing tray.
2. Water remains in the tray during the soaking stage.
3. The drainage pump removes excess water.

The tray also has a passive drainage opening.

The firmware controls the filling and drainage operations through relay outputs.

**Important:** The current configuration does not include a water-level sensor. Pump operation is therefore controlled by configured time intervals rather than direct water-level feedback.

## 6. Climate Control Hardware

The DHT22 monitors environmental temperature and humidity.

The ESP32 uses these measurements to control the cooling fan through a relay module.

Automatic climate control supports configurable thresholds and hysteresis to reduce unnecessary relay switching.

## 7. Physical Layout

The hardware is intended to be installed around the growing trays and the water circulation system.

The ESP32 and relay modules should be positioned in a protected enclosure, away from water, excessive humidity, and condensation.

The pumps and cooling fan should be connected through appropriately rated relay contacts and a suitable power supply.

## 8. Power and Electrical Safety

The system combines low-voltage control electronics with externally powered actuators.

The following precautions should be observed:

- Use a power supply appropriate for each connected device.
- Verify relay contact voltage and current ratings.
- Keep mains-voltage connections isolated from low-voltage electronics.
- Protect electrical connections from water and condensation.
- Use appropriate fuses and electrical protection.
- Ensure that pumps cannot operate without adequate water supply.
- Verify the relay's actual active state before connecting pumps.

All electrical connections must be checked before powering the system.

## 9. Hardware Configuration Summary

| Parameter | Value |
|---|---|
| Main Controller | ESP32 |
| Temperature/Humidity Sensor | DHT22 |
| Real-Time Clock | DS3231 |
| Display | 16x2 I2C LCD |
| LCD I2C Address | `0x27` |
| Drainage Pump GPIO | `13` |
| Cooling Fan GPIO | `26` |
| Water Supply Pump GPIO | `27` |
| Relay Activation | Active LOW |
| Water-Level Sensor | Not installed |

## 10. Hardware Expansion

Potential future improvements include:

- Water-level monitoring.
- Additional environmental sensors.
- Independent irrigation zones.
- Pump current monitoring.
- Hardware emergency shutdown.
- Expanded relay and actuator control.

These improvements are not part of the current hardware configuration.