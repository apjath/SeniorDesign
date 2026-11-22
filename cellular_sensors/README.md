# BlueSense cellular sensors

Combined firmware for the Nordic nRF9151 DK: DS18B20 temperature on P0.02,
SEN0189 turbidity on P0.14/A0, and cellular TCP telemetry to the C++ receiver.
Based on the working `/Users/penelope/blinky` sensor project and the cellular
client plus `server/server.cpp` in the supplied `SeniorDesign.zip`.
The Python server in that ZIP is not used. Original files are untouched.

## Start here

1. Keep the DK Board Configurator settings that fixed the sensors:
   **VDD (nPM VOUT1) = 3.3 V**, **Connect port VCOM0 = on**, and
   **VCOM0 HWFC autodetect lines = off**. Write the settings to the board.
2. Build/run `server/server.cpp` on your cellular-accessible server (below).
3. Check `firmware/src/app_config.h`: the destination is the ZIP's
   **44.220.162.17:8080**. Change it if the server's public IP has changed.
   The APN remains **onomondo** in `firmware/prj.conf`.
4. Build with **nrf9151dk/nrf9151/ns**, using sysbuild. The secure-only target
   is rejected by the application because the modem requires `/ns`.
5. Flash the complete sysbuild image and open VCOM0 at **115200 baud,
   8 data bits, no parity, 1 stop bit, no flow control**.

## Build and flash

Verified SDK: **nRF Connect SDK v3.4.2**, the version installed on this computer.
The ZIP had caches from v3.4.0; those caches are intentionally not reused.

### VS Code

Zephyr can fail if the project path contains spaces. Copy/extract this folder
into a path without spaces, for example `/Users/penelope/cellular_sensors`,
then open `BlueSense.code-workspace` in VS Code. In nRF Connect, add/open the
`firmware` application, create a build configuration for **nrf9151dk/nrf9151/ns**,
select SDK/toolchain v3.4.2, and enable **sysbuild**. Build, then flash the whole
build configuration, including TF-M (not just the non-secure application).

### Build directly from the current folder, even with spaces

From this project's root directory:

```sh
python3 tools/build_firmware.py
```

The helper uses the installed Nordic toolchain and a temporary source/build
folder without spaces. It exports `artifacts/merged.hex`, the generated
configuration/device tree, build log, and source hashes. It does not flash.
Use `--sdk PATH --toolchain PATH` on a machine with different installation paths.
The temporary build path is printed and retained for debugging.

To flash with nRF Connect for Desktop Programmer, select the DK, add
`artifacts/merged.hex`, and write the application image. This merged HEX includes
TF-M and the non-secure application; it is not a modem firmware update.
Alternatively, from an nRF Connect terminal, flash the retained build:

```sh
west flash -d /path/printed/by/the/build/helper/build
```

For a standard nRF Connect terminal build in a path without spaces:

```sh
west build --sysbuild -b nrf9151dk/nrf9151/ns -d firmware/build firmware
west flash -d firmware/build
```

## C++ server

Copy the updated `server/server.cpp` to the Linux/EC2 server, then run:

```sh
g++ -std=c++17 -O2 -Wall -Wextra server.cpp -o server
./server
```

The default listening port is **TCP 8080**; `./server 9000` overrides it.
If an older receiver is running on 8080, stop that instance before starting
this one. The server machine's firewall and EC2 security group must permit the
cellular connection to TCP 8080. A server bound on a laptop's private LAN address
is not automatically reachable from the cellular network.

This is the ZIP's raw TCP protocol, not HTTP. The updated receiver assembles a
whole newline-terminated record across multiple `recv()` calls, prints it, and
closes that connection. It bounds records to 4096 bytes and uses a 15-second
receive inactivity timeout. It is a simple single-client-at-a-time prototype
receiver; it prints readings but does not store them in a database.

## Readings and transmission

- Sample both sensors approximately every **2 seconds**; print each sample locally.
- Send the newest sample approximately every **10 seconds after each attempt**
  while LTE registration and the default PDN are active.
- Open a fresh TCP connection for each sample, matching the server's lifecycle.
- Bound connection attempts to 30 seconds and sends to 10 seconds. Failed sends
  are retried with the latest sample on the next cycle; sampling keeps running.
- Continue waiting if registration takes longer than 120 seconds. Resume sending
  when registration/PDN becomes available again. Offline samples are not queued
  or persisted, so this is live monitoring rather than lossless logging.

Example payload (values shown for illustration):

```json
{"sequence":42,"uptime_ms":84000,"temperature_c":22.562,"temperature_error":0,"turbidity_pin_mv":1110,"turbidity_sensor_mv":3552,"turbidity_ntu_estimate":1907,"turbidity_error":0}
```

Each JSON object ends with a newline. Sequence and uptime restart at boot;
uptime is milliseconds since boot, not wall-clock time. An error field of 0
means that sensor read succeeded. Failed reads have a negative error code and
`null` measurement fields; the other sensor can still report successfully.

The 22k/10k divider conversion and turbidity curve come from the working sensor
code. NTU remains an **uncalibrated estimate**. Outside the curve's 2.5–4.2 V
range, NTU is `null` while the measured voltages remain available. This replaces
the old misleading 3000-NTU fallback below 2.5 V.

`[TCP] Sent sample ...` means the socket accepted all bytes, not that the server
stored or acknowledged them. Confirm end-to-end reception with the server's
`Received: ...` output. Transport is the same unencrypted TCP used by the ZIP.

## Wiring (power off before changes)

| Connection | DK destination |
| --- | --- |
| DS18B20 VCC | VDD, verified at 3.3 V |
| DS18B20 DATA | P0.02/D2, with 4.7k pull-up to VDD |
| DS18B20 GND | GND |
| SEN0189 adapter VCC | 5V/VDD_5V |
| SEN0189 adapter GND | Shared GND |
| SEN0189 analog OUT | 22k resistor to P0.14/A0 junction |
| P0.14/A0 junction | 10k resistor to GND |

Set the SEN0189 adapter switch to **A**. Do not connect its analog OUT directly
to P0.14. Keep the temperature sensor's pull-up on 3.3 V, not on 5 V.
The firmware overlay selects AIN1 for P0.14 and removes UART0 RTS/CTS from its
pin configuration. The separate **VCOM0 HWFC off** board setting is still needed.

## Validation and troubleshooting

Completed on November 21, 2026:

- Full sysbuild passed for `nrf9151dk/nrf9151/ns` on SDK v3.4.2; exported
  `artifacts/merged.hex` includes TF-M and the application.
- Generated configuration confirms the modem, non-secure execution, DS18B20,
  1-Wire GPIO bus, and SAADC are enabled. The generated device tree retains
  P0.02, AIN1/P0.14, and UART0 without RTS/CTS.
- All host tests below passed, including actual localhost TCP reception.
- No firmware was flashed and no connection to the remote server was made.

The SDK reports its Partition Manager deprecation and TF-M experimental/CMake
warnings. The application builds without compiler warnings. Partition Manager
is retained from the supplied cellular project's sysbuild configuration.

```sh
python3 tests/test_integration.py
```

The host tests compile the real telemetry formatter and C++ server, then check
sensor scaling, negative temperatures, null/error fields, bounded formatting,
fragmented TCP delivery, repeated connections, truncated/oversized input, and
invalid server ports. These tests use localhost, not the cellular endpoint.

- Sensor JSON appears but LTE never registers: check active SIM/APN, antenna,
  coverage, and `[LTE]`/`[PDN]` errors.
- LTE/PDN active but TCP fails: check server public IP, listening process, and
  TCP 8080 firewall/security group. Do not substitute a private LAN IP.
- Turbidity voltage drops again: verify VCOM0 HWFC is off and the 22k/10k divider.
- Temperature read error: check 3.3 V VDD and the 4.7k pull-up.

The software build and localhost tests can be verified without touching the DK.
Actual sensor operation with the modem active and reception at the remote server
still require a hardware test after flashing.
