# uStepper S32 WiFi Shield 

This repository provides you with the three basic code snippets relevant for the uStepper S32 WiFi Shield:

1. **uStepper WiFi GUI** - providing you with an easy and intuitive way to control a single uStepper S32 manually while also providing the ability to record and replay sequences of operation
2. **UART bridge** - a simple piece of software that bridges the uStepper S32 Modbus interface to the RS485 physical interface on the uStepper S32 WiFi Shield
3. **ESPHome** - enabling you to expose the uStepper S32 Modbus interface in ESPHome compatile smart home systems which at the time of writing is Home Assistant and to some extent Homey

## Flashing the binaries
To get the functionality of either GUI, Modbus RTU or ESPHome interface we have provided the compiled binaries for you to upload using the Espressif Flash Download Tool:

https://docs.espressif.com/projects/esp-test-tools/en/latest/esp32/production_stage/tools/flash_download_tool.html

Simply connect the uStepper S32 WiFi Shield to you computer using the USB-C interface, open the tool, select ESP32-C3 as chip and press OK. You now see the picture where you must select the binary and ensure the right column says 0x0000. Select the appropriate COM port - if it is not available, find the boot and reset buttons on the uStepper S32 WiFi Shield, press and hold boot and shortly press reset before releasing boot again - now the board is forced into programming mode and should be visible as a COM port. Push start and wait until the programming is done.

![ESP Flash Tool](doc/espflashtool.jpg)

## Building the code
If you for some reason wish not to use the compiled binaries and build the code yourself then that is of course also an option. To build the code for the uStepper S32 WiFi Shield GUI and UART Bridge, you must use the Ardunio IDE with library dependencies installed and support for ESP32C3 boards. For the ESPHome code a .yaml file is provided to be compiled in ESPHome.

## uStepper WiFi GUI
The uStepper S32 WiFi GUI is hosted on the WiFi shield and thus requires no application on your interface device - meaning that you can connect to the WiFi Shields Exposed Access Point, open a browser and enter 192.168.4.1 to get the interface exposed on any device.

![uStepper S32 WiFi GUI](doc/wifigui.png)

## Modbus RTU Connection
Max 200 m cable length. 
Characteristic impedance 100 - 130 Ohm. 
Shunt capacitance < 100 pF/m. 

![Modbus RTU wiring example](doc/modbusRTUwiring.png)

### Common ground: 
All network nodes must share a common ground connection as the bus signals shall refer to the same voltage potential. 

### Network termination: 
120 Ohm resistors shall be connected between the two RS485 signal wires at each end-point of the bus wire. The resistor value shall match the characteristic impedance of the cable.

## Modbus Protocol description
Details on the protocol can be found here:

[Modbus Documentation](https://github.com/uStepper/uStepperS32/blob/modbusfeature/docs/ModbusUtilitiesDocumentation.md)

## ESPHome Modbus Interface
Loading the ESPHome binary on the uStepper S32 WiFi Shield and the Modbus example code on the uStepper S32 enables the integration of uStepper S32 in e.g., Home Assistant.

![ESPHome interface](doc/esphome.png)

The provided `examples/ESPHome/ustepper.yaml` configuration talks Modbus RTU at
**500000 baud** (pins 20/21 to the S32 Serial2). The baud rate must match the S32
sketch:

```cpp
stepper.modbus.modbusEnable(&stepper, 1, 500000);
```

- `uStepperS32code/examples/03_Applications/ModbusSlave` - standard step/direction and closed-loop control
- `uStepperS32code/examples/03_Applications/ModbusSlaveCompliantPosition` - compliant position / torque control (the shaft must be free and stationary at reset for the electrical-angle calibration)

The YAML includes both the standard entities and the **compliant position**
profile: compliance torque limit, global torque limit, yield band, response
preset, quiet hold band, direct torque mode, torque outputs enable/freewheel,
zero-position, compliant stop/hold and clear-fault commands, plus telemetry for torque position,
torque command, coil current, effective yield band, target error, velocity,
saturation/overtemp flags and faults. The compliant-position entities only act
when the S32 runs the TORQUE-mode firmware; with the standard firmware they are
ignored / read zero. The manual position gain registers (Kp/Kd/Ki, 37/39/41)
are kept hidden from Home Assistant to keep the UI simple, but remain in the
Modbus register map for advanced tuning (documented in
`docs/ModbusUtilitiesDocumentation.md` of the uStepperS32 library). Use the
"Set response preset" select for normal response tuning.

The YAML is tuned for responsive Home Assistant control: polling every 250 ms
with `turnaround_time: 20ms` (ESPHome's 600 ms default makes the UI sluggish and
causes refused polls) and all numbers as plain number inputs.

- **Set loop mode**: Open loop, Closed loop, Compliant, Direct torque.
  With `ModbusSlaveCompliantPosition` all four can be switched at runtime
  (compliant/direct torque use the boot-time electrical calibration). With the
  standard `ModbusSlave` sketch only Open/Closed loop are available; Compliant
  and Direct torque are rejected and the select reverts.
- **Set mode**: Speed, Absolute Angle, Relative Angle. In open/closed loop
  Speed commands driver RPM; in Compliant loop mode Speed is a velocity reference
  through the compliant position loop. Direct torque uses the "Direct Torque"
  number and ignores Set mode.
- Default max velocity is 500 RPM and max acceleration 100 rev/s² (from the
  example sketches); the Speed command ("Set RPM") starts at 0.
- "Move Steps" (legacy Relative Steps mode) is hidden; manual Kp/Kd/Ki are
  hidden as well but remain on the Modbus register map.
- "Torque Outputs" is a persistent enable/freewheel switch; "Zero Position",
  "Compliant Stop" and "Clear Torque Fault" are one-shot commands that reset
  themselves after being applied.
- **Set brake mode**: Freewheel, Cool brake, Hard brake, Compliant stop. In
  TORQUE mode Freewheel releases the outputs and Compliant stop stops and holds
  the current position within the compliance/global torque limit (the one-shot
  "Compliant Stop" switch performs the same action); Cool/Hard brake are
  standard step-driver standstill modes and are ignored in TORQUE mode.

Rebuild the firmware from this YAML in ESPHome (or use the pre-built
`esphome.bin` for the original entity set) and re-flash the WiFi shield. If you
use a different baud rate in ESPHome, change the S32 `modbusEnable(..., baud)`
call to the same value.

## WiFi Shield Schematic
The uStepper S32 WiFi Shield embeds an SP3485 transceiver and other components as shown on the schematic here:

![Schematic](doc/schematic.png)