# uStepper S32 WiFi Shield

This repository contains the software for the uStepper S32 WiFi Shield:

- **WiFi GUI** - browser interface for manual control, recording and replay of motions.
- **UART bridge** - bridges the uStepper S32 Modbus RTU interface to the shield's RS-485 interface.
- **ESPHome** - exposes the uStepper S32 Modbus interface to Home Assistant and compatible systems.

## Flashing pre-built binaries

The compiled applications can be flashed with the
[Espressif Flash Download Tool](https://docs.espressif.com/projects/esp-test-tools/en/latest/esp32/production_stage/tools/flash_download_tool.html).

1. Connect the WiFi Shield over USB-C.
2. Select **ESP32-C3** and choose the matching binary:

   | Application | Binary |
   |---|---|
   | WiFi GUI | `examples/WiFiGUI/uStepperWiFi/uStepperWiFi_combined.bin` |
   | UART bridge | `examples/uartbridge/uartbridge.bin` |
   | ESPHome (original entity set) | `examples/ESPHome/esphome.bin` |

3. Select the shield's COM port and set the flash address to **0x0000**.
4. Start the flash and wait for completion.

If the COM port is not detected, hold **boot**, press and release **reset**,
then release **boot** to enter programming mode.

## Building from source

- **WiFi GUI / UART bridge:** Arduino IDE with ESP32-C3 board support and the
  required libraries installed.
- **ESPHome:** compile `examples/ESPHome/ustepper.yaml` in ESPHome.

## WiFi GUI

The shield hosts the GUI and creates its own access point. Connect to the
shield's WiFi access point and open `http://192.168.4.1` in a browser.

![uStepper S32 WiFi GUI](doc/wifigui.png)

## Modbus RTU connection

- Maximum cable length: 200 m
- Characteristic impedance: 100-130 Ohm
- Shunt capacitance: < 100 pF/m
- All nodes must share a common ground.
- Fit 120 Ohm termination resistors between the two RS-485 signal wires at
  both bus ends.

![Modbus RTU wiring example](doc/modbusRTUwiring.png)

Full register documentation:
[Modbus documentation](https://github.com/uStepper/uStepperS32/blob/master/docs/ModbusUtilitiesDocumentation.md).

The UART bridge example uses **9600 baud**; the ESPHome configuration uses
**500000 baud**. The S32 sketch baud rate must match the interface you use:

```cpp
stepper.modbus.modbusEnable(&stepper, 1, 500000); // ESPHome / 500 kbaud master
```

Examples on the S32:

- `uStepperS32code/examples/03_Applications/ModbusSlave` - open/closed loop
  control (128 microsteps so the 100 rev/s^2 default fits TMC AMAX).
- `uStepperS32code/examples/03_Applications/ModbusSlaveCompliantPosition` -
  compliant position/torque control; keep the shaft free and stationary at
  reset for electrical-angle calibration.

## ESPHome / Home Assistant

The example configuration `examples/ESPHome/ustepper.yaml` exposes the standard
Modbus controls and the compliant-position profile.

![ESPHome interface](doc/esphome.png)

To use it, run a Modbus slave sketch on the S32 (500000 baud), compile the YAML
in ESPHome and flash the WiFi Shield.

Main controls:

- **Set loop mode:** Open loop, Closed loop, Compliant, Direct torque. All four
  switch at runtime with `ModbusSlaveCompliantPosition`; the standard
  `ModbusSlave` sketch supports Open/Closed loop only.
- **Set mode:** Speed, Absolute Angle, Relative Angle. In Compliant loop mode
  Speed uses the compliant velocity loop; Direct torque ignores Set mode.
- **Set brake mode:** Freewheel, Cool brake, Hard brake, Compliant stop. In
  TORQUE mode Freewheel releases the outputs; Compliant stop holds the current
  position within the compliance/global torque limit.
- **Compliant Stop**, **Zero Position** and **Clear Torque Fault** are one-shot
  commands (the switch resets after being applied).
- **Torque Outputs** is a persistent enable/freewheel switch.
- Manual gains (Kp/Kd/Ki) and legacy Move Steps are hidden from the UI but
  remain available in the Modbus register map.
- Default max velocity is 500 RPM and max acceleration is 100 rev/s^2. The
  effective acceleration limit depends on the sketch's microstepping setting
  (see the library README). `ModbusSlave` uses 128 microsteps so 100 rev/s^2 is
  achievable; TORQUE control is independent of microstepping.

The YAML uses 250 ms polling, `turnaround_time: 20ms` and `send_wait_time:
500ms` for responsive updates. WiFi power save is disabled for link stability.
If you change the baud rate in the YAML, change the `modbusEnable(..., baud)`
call in the S32 sketch to match.

## Schematic

![uStepper S32 WiFi Shield schematic](doc/schematic.png)
