# Safety and Recovery

## 1. Overview

Smart Greenhouse implements several safety mechanisms designed to prevent uncontrolled hardware operation and ensure predictable system behavior during abnormal conditions.

The system monitors actuator operating time, preserves critical operational state, validates sensor measurements, and provides recovery procedures after unexpected power interruptions.

The main objectives are:

- Prevent pumps from operating indefinitely.
- Avoid unintended actuator activation.
- Restore a safe operating state after power loss.
- Detect suspicious sensor measurements.
- Limit repeated recovery attempts.
- Allow manual intervention when automatic recovery is unavailable.

## 2. Pump Safety

### 2.1 Maximum Operating Time

Each pump operation is monitored using elapsed-time tracking.

The firmware records the start time and expected duration of an active pumping operation.

A maximum operating time is enforced to prevent a pump from remaining active indefinitely due to an unexpected state transition or software malfunction.

If the operating time exceeds the configured safety limit, the firmware stops the pumps and initiates the appropriate fault-handling procedure.

### 2.2 Actuator Control

Water supply and drainage pumps are controlled independently through relay outputs.

The firmware explicitly switches off the relevant relay outputs when:

- A watering operation completes.
- A watering operation is manually stopped.
- A safety timeout occurs.
- A recovery procedure finishes.

The default relay logic is active-low.

```cpp
#define RELAY_ON  LOW
#define RELAY_OFF HIGH
```

## 3. Persistent Operational State

The firmware uses the ESP32 Preferences storage system to preserve critical watering information across device restarts.

The following information is stored:

| Parameter | Purpose |
|---|---|
| `active` | Indicates whether a watering operation was active |
| `state` | Last known watering state |
| `stateUnix` | Timestamp associated with the stored state |
| `pumpActive` | Indicates whether a pump was operating |
| `pumpStart` | Recorded pump start time |
| `pumpEnd` | Expected pump completion time |
| `pumpDuration` | Configured pump operating duration |
| `recoveryCount` | Number of recovery attempts |
| `recoveryFault` | Indicates whether recovery lockout is active |

Persistent state allows the firmware to determine what operation was interrupted before the ESP32 restarted.

## 4. Power Loss Recovery

An unexpected power interruption can occur while a watering operation is in progress.

On restart, the firmware evaluates the previously stored state and determines the appropriate recovery procedure.

### 4.1 Interrupted Drainage

If power is lost during drainage and the previously calculated completion time is still in the future, the firmware can resume drainage for the remaining duration.

An additional compensation period is applied to account for the interruption.

The resumed operation is bounded by the original configured duration and the recovery compensation limit.

### 4.2 Interrupted Filling or Soaking

If power is lost during filling or soaking, the firmware does not blindly resume the interrupted operation.

Instead, it initiates a controlled recovery drainage procedure to return the growing tray to a safer condition.

### 4.3 Recovery Drainage

Recovery drainage is a separate safety procedure and is not part of the normal watering sequence.

The recovery drainage duration is configured independently.

Current default:

| Parameter | Value |
|---|---|
| Recovery Drain Duration | 120 seconds |
| Maximum Recovery Attempts | 3 |

## 5. Recovery Lockout

Repeated unsuccessful recovery attempts can indicate an underlying hardware or operational problem.

To prevent continuous automatic recovery attempts, the firmware limits the number of recovery procedures.

After three recovery attempts, the system activates recovery fault lockout.

While recovery fault lockout is active:

- Automatic pump activation is blocked.
- New automatic watering operations cannot proceed.
- Manual intervention is required.

The lockout remains active until the recovery fault is manually reset.

## 6. Manual Intervention

The system provides manual controls for stopping watering operations and resetting recovery faults.

### 6.1 Emergency Stop

The stop operation:

- Deactivates the water supply pump.
- Deactivates the drainage pump.
- Clears the active watering operation.
- Returns the watering controller to the idle state.
- Updates persistent operational state.

If preventive drainage was manually stopped, the firmware suppresses its automatic restart for the remainder of the current day.

### 6.2 Recovery Reset

The manual recovery reset operation:

- Clears the recovery fault.
- Resets recovery tracking.
- Returns the watering controller to the idle state.
- Deactivates the water-related relay outputs.
- Updates persistent state.

When necessary, the reset operation also prevents an immediately due preventive drainage operation from automatically restarting.

## 7. Sensor Validation

Environmental measurements are validated before being used by the climate control system.

The firmware checks whether measurements are finite and within the expected physical ranges.

Current validation ranges:

| Measurement | Accepted Range |
|---|---|
| Temperature | -40°C to 80°C |
| Relative Humidity | 0% to 100% |

The firmware also checks for suspicious measurement changes.

Potentially abnormal readings require repeated matching measurements before being accepted.

This reduces the risk of sudden sensor fluctuations causing inappropriate climate control decisions.

## 8. Preventive Drainage Protection

Preventive drainage is implemented as a separate maintenance operation.

It is independent of the normal watering cycle.

The system checks whether preventive drainage is due and whether another watering or recovery operation is active before starting it.

Manual interruption or recovery reset prevents the preventive drainage scheduler from immediately restarting the operation.

A completed preventive drainage operation updates the stored maintenance date.

## 9. Safe Operating Principles

The safety mechanisms follow several general principles:

- **Fail-safe behavior:** stop water pumps when an operation cannot continue safely.
- **Bounded execution:** prevent unlimited pump operating time.
- **State persistence:** preserve critical information across unexpected restarts.
- **Controlled recovery:** distinguish between interrupted drainage and other interrupted watering stages.
- **Fault isolation:** prevent repeated automatic activation when recovery attempts fail.
- **Manual override:** allow the operator to stop equipment and reset recovery faults.

## 10. Known Hardware Limitations

The current hardware configuration has several limitations that should be considered during operation.

- No water-level sensor is installed.
- Pump operation is controlled by configured time intervals.
- Actual water flow depends on pump performance and installation conditions.
- The system cannot directly confirm whether a pump successfully moved water.
- Sensor validation cannot detect every possible hardware failure.
- Software-based pump protection does not replace independent electrical protection.

Future improvements may include water-level sensors, pump current monitoring, independent hardware shutdown, and additional fault detection mechanisms.

## 11. Recovery State Flow

```mermaid
flowchart TD
    A[ESP32 Restart] --> B{Previous Operation Active?}

    B -->|No| C[Normal Startup]
    B -->|Yes| D{Interrupted State}

    D -->|Draining| E{Planned End Still Future?}
    E -->|Yes| F[Resume Remaining Drainage]
    E -->|No| C

    D -->|Filling or Soaking| G[Start Recovery Drainage]

    G --> H{Recovery Attempts Below Limit?}
    H -->|Yes| I[Execute Recovery]
    H -->|No| J[Recovery Fault Lockout]

    I --> K{Recovery Successful?}
    K -->|Yes| C
    K -->|No| J

    F --> C
    J --> L[Manual Recovery Reset]
    L --> C
```

## 12. Future Safety Improvements

Potential future improvements include:

- Physical emergency stop button.
- Independent pump power cutoff.
- Water-level sensors.
- Pump current monitoring.
- Detection of disconnected or stalled pumps.
- Watchdog-triggered fault logging.
- More detailed hardware diagnostics.
- Notifications when recovery faults occur.

These improvements are not part of the current implementation unless explicitly stated otherwise.