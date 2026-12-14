# Watering System

## 1. Overview

The Smart Greenhouse irrigation system automates bottom watering using two independently controlled diaphragm pumps.

The system fills the growing tray with water, maintains the water for a configurable soaking period, and then removes excess water through a drainage pump.

The irrigation process is controlled by the ESP32 using a state-based execution model.

The subsystem supports:

- Automated irrigation cycles.
- Configurable filling, soaking, and drainage durations.
- Scheduled watering.
- Manual watering control.
- Manual cycle interruption.
- Preventive drainage.
- Recovery after unexpected power interruptions.

## 2. Hardware Configuration

The irrigation subsystem uses two R385 diaphragm pumps.

| Component | Function | GPIO |
|---|---|---|
| Water Supply Pump | Fills the growing tray | GPIO 27 |
| Drainage Pump | Removes excess water | GPIO 13 |

Both pumps operate at 12V DC and are switched through relay modules.

The relay outputs use active-low logic:

```cpp
#define RELAY_ON  LOW
#define RELAY_OFF HIGH
```

The water supply pump and drainage pump are controlled independently.

## 3. Normal Irrigation Cycle

A normal irrigation cycle consists of three sequential stages:

<box-placeholder/>

### 3.1 Filling

The water supply pump is activated to fill the growing tray.

The pump operates for the configured filling duration.

When the filling stage completes, the controller transitions to the soaking stage.

### 3.2 Soaking

Both water pumps remain inactive during this stage.

Water remains in the tray for the configured soaking duration, allowing the growing medium to absorb moisture.

When the soaking period ends, the controller transitions to drainage.

### 3.3 Draining

The drainage pump is activated to remove excess water from the growing tray.

The pump operates for the configured drainage duration.

After drainage completes, the controller switches off the water-related outputs and returns to the idle state.

### 3.4 Cycle Completion

Once all three stages have completed successfully:

- Both water pumps are switched off.
- The active cycle flag is cleared.
- Persistent watering state is updated.
- The completion event is recorded.
- The controller returns to the idle state.

## 4. Watering State Machine

The irrigation controller uses the following states:

| State | Description |
|---|---|
| `WATER_IDLE` | No active watering operation |
| `WATER_FILLING` | Water supply pump is operating |
| `WATER_SOAKING` | Water is held in the growing tray |
| `WATER_DRAINING` | Drainage pump is operating |
| `WATER_LONG_DRAINING` | Preventive or recovery drainage is operating |

The normal watering sequence is:

```mermaid
stateDiagram-v2
    [*] --> WATER_IDLE

    WATER_IDLE --> WATER_FILLING: Start watering
    WATER_FILLING --> WATER_SOAKING: Filling completed
    WATER_SOAKING --> WATER_DRAINING: Soaking completed
    WATER_DRAINING --> WATER_IDLE: Drainage completed

    WATER_IDLE --> WATER_LONG_DRAINING: Start maintenance drainage
    WATER_LONG_DRAINING --> WATER_IDLE: Drainage completed
```

Preventive drainage is a separate maintenance operation and is not part of the normal three-stage irrigation sequence.

## 5. Irrigation Parameters

The irrigation controller uses configurable time intervals.

| Parameter | Description |
|---|---|
| Filling Duration | How long the water supply pump operates |
| Soaking Duration | How long water remains in the tray |
| Drainage Duration | How long the drainage pump operates |
| Maximum Pump Operating Time | Safety limit for pump operation |
| Recovery Drain Duration | Duration of emergency recovery drainage |
| Preventive Drain Duration | Duration of scheduled maintenance drainage |
| Preventive Drain Interval | Number of days between preventive drainage operations |

The parameters can be adjusted through the management interface.

## 6. Automatic Scheduling

The system supports scheduled irrigation operations.

The real-time clock (DS3231) provides date and time information used to evaluate scheduled watering events.

When a scheduled watering time is reached, the controller checks whether a new cycle can safely begin.

An active watering cycle or recovery fault prevents another automatic cycle from starting.

Scheduled operations are processed independently of the web interface.

## 7. Preventive Drainage

Preventive drainage is a separate maintenance procedure intended to periodically operate the drainage system.

It is independent of normal irrigation.

The controller checks whether preventive drainage is due according to the configured interval and the last recorded maintenance date.

Before starting, the system verifies that:

- No normal watering cycle is active.
- No recovery fault is active.
- Preventive drainage is due.
- The operation has not been manually suppressed for the current day.

When preventive drainage completes, the maintenance date is updated.

Manual interruption prevents an immediate automatic restart on the same day.

## 8. Manual Control

The web interface provides manual irrigation controls.

The operator can:

- Start a watering cycle.
- Stop an active watering operation.
- Configure irrigation parameters.
- Start preventive drainage.
- Monitor the current watering stage.

Manual stop deactivates both water pump outputs, clears the active cycle, and returns the controller to the idle state.

## 9. Execution and Timing

The irrigation controller is updated continuously from the main ESP32 loop.

Time-based transitions are handled using elapsed-time tracking rather than blocking delays.

This allows the ESP32 to continue processing HTTP requests, reading sensors, and updating climate control while irrigation operations are running.

The watering subsystem therefore operates alongside other system functions.

## 10. Persistent State

Critical irrigation information is stored using ESP32 Preferences.

The stored information includes:

- Current watering state.
- Active cycle status.
- Pump operation status.
- Pump start and expected completion timestamps.
- Configured pump duration.
- Recovery attempt counter.
- Recovery fault status.

This information allows the controller to evaluate interrupted operations after an unexpected restart.

Detailed recovery behavior is documented in [Safety and Recovery](safety-and-recovery.md).

## 11. Hardware Limitations

The current irrigation system does not use a water-level sensor.

Consequently:

- Filling is controlled by time rather than measured water level.
- Drainage is controlled by time rather than measured remaining water.
- Actual water volume depends on pump performance and installation conditions.
- The controller cannot independently confirm whether a tray has been filled or emptied completely.

The growing tray also includes a passive drainage opening.

## 12. Future Improvements

Potential improvements include:

- Water-level monitoring.
- Flow sensors.
- Independent irrigation zones.
- Adaptive filling durations.
- Pump performance monitoring.
- More advanced irrigation scheduling.
- Per-tray watering configurations.

These features are not part of the current implementation unless explicitly stated otherwise.