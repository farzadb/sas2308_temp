# sas2308_temp

A small Linux command-line tool that reads the IOC (I/O Controller) chip temperature from a Broadcom/LSI SAS2308-based HBA via the `mpt3sas` kernel driver's ioctl interface. No external dependencies, no third-party tools required.

## Background

The SAS2308 ASIC has an on-die temperature sensor exposed via MPI2 firmware configuration pages. On Linux, the `mpt3sas` driver does not surface this through hwmon/sysfs, but it does expose a raw firmware passthrough interface via `/dev/mpt2ctl` (SAS2 generation) or `/dev/mpt3ctl` (SAS3 generation). This tool uses that interface to issue a two-step MPI2 CONFIG read for IO Unit Page 7, which contains the IOC temperature.

On FreeBSD/TrueNAS CORE this is trivially available via `sysctl` or `mpsutil`. On Linux/TrueNAS SCALE it was not — hence this tool.

## Target hardware / software

- **HBA**: Broadcom/LSI SAS2308 (PCI ID `1000:0087`), IT mode firmware
- **Driver**: `mpt3sas` (in-kernel), exposes `/dev/mpt2ctl` for SAS2 generation hardware
- **OS**: Linux — tested on TrueNAS SCALE 25.10 (Debian/kernel 6.x) and Proxmox VE 9

## Dependencies

- **Build**: `gcc`, `make` — no kernel headers required, no external libraries
- **Runtime**: root access (`/dev/mpt2ctl` is `0600 root`), `mpt3sas` driver loaded

## Build

```bash
make
```

Or manually:

```bash
gcc -Wall -Wextra -O2 -std=c99 -o sas2308_temp sas2308_temp.c
```

## Usage

```bash
sudo ./sas2308_temp                        # plain text, default device
sudo ./sas2308_temp /dev/mpt2ctl           # explicit device path
sudo ./sas2308_temp --json                 # JSON output
sudo ./sas2308_temp --json /dev/mpt2ctl    # JSON + explicit device
```

**Note**: SAS2-generation hardware (SAS2308) uses `/dev/mpt2ctl`. SAS3-generation hardware uses `/dev/mpt3ctl`. If unsure, try both.

## Output

Plain text:
```
IOC Temperature: 54 C
```

JSON (`--json`):
```json
{"temp_c": 54}
```

## Exit codes

| Code | Meaning |
|------|---------|
| `0`  | Success |
| `1`  | Usage error or out of memory |
| `2`  | Device not found, permission denied, or no IOC responded |
| `3`  | MPI2 / firmware error |

## How it works

1. Opens `/dev/mpt2ctl` (or the specified device path).
2. Probes IOC numbers 0–7 with `MPT3IOCINFO` to find the first responding controller — handles multi-HBA systems gracefully.
3. Issues a two-step MPI2 CONFIG read for **IO Unit Page 7**:
   - **Step 1** (`Action = PAGE_HEADER`): asks firmware for the page length.
   - **Step 2** (`Action = READ_CURRENT`): provides a DMA buffer of the correct size; firmware fills it with the page data.
4. Reads `IOCTemperature` (U16) and `IOCTemperatureUnits` from the page. Converts Fahrenheit to Celsius if needed.
5. Prints the result and exits.

The kernel driver intermediates all hardware access and DMA. The tool never touches hardware registers directly.

The MPI2 struct definitions are embedded directly in the source (no kernel headers needed at build time), sourced from:

| Kernel file | Definitions used |
|-------------|-----------------|
| `drivers/scsi/mpt3sas/mpt3sas_ctl.h` | `mpt3_ioctl_command`, `MPT3COMMAND`, `MPT3IOCINFO` |
| `drivers/scsi/mpt3sas/mpi/mpi2.h` | `MPI2_FUNCTION_CONFIG`, `MPI2_IOCSTATUS_*` |
| `drivers/scsi/mpt3sas/mpi/mpi2_cnfg.h` | `Mpi2ConfigRequest_t`, `Mpi2ConfigReply_t`, `Mpi2IOUnitPage7_t` |

## MQTT / Home Assistant integration

The companion script `sas2308_mqtt.sh` polls the temperature over SSH and publishes it to an MQTT broker with Home Assistant auto-discovery. Intended to run on a separate Linux host (e.g. Proxmox) that can SSH into the machine running the HBA.

### Setup

1. Copy `sas2308_temp` to the machine with the HBA (e.g. TrueNAS SCALE):
   ```bash
   scp sas2308_temp user@truenas:/root/
   ```

2. Allow passwordless sudo for the binary. Add to `/etc/sudoers`:
   ```
   your_user ALL=(ALL) NOPASSWD: /root/sas2308_temp
   ```

3. Set up passwordless SSH from the polling host to the HBA host:
   ```bash
   ssh-keygen -t ed25519 -N '' -f ~/.ssh/id_ed25519
   ssh-copy-id user@truenas-ip
   ```

4. Edit `sas2308_mqtt.sh` and set your `MQTT_HOST`, `TRUENAS`, and `DEVICE` variables.

5. Copy the script to the polling host and add a cron job:
   ```bash
   cp sas2308_mqtt.sh /usr/local/bin/
   chmod +x /usr/local/bin/sas2308_mqtt.sh
   echo "* * * * * root /usr/local/bin/sas2308_mqtt.sh" > /etc/cron.d/sas2308_temp
   ```

The sensor will appear in Home Assistant under **Settings → Devices & Services → MQTT** as "SAS2308 HBA" with a "SAS2308 IOC Temperature" entity.

## Known limitations

- Only tested on SAS2308 (`1000:0087`). May work on other SAS2xxx chips supported by `mpt3sas`.
- Firmware must support IOUnitPage7 version 0x05. IT-mode firmware from ~2017 onwards should qualify.
- Some OEM variants (certain Dell H310 rebadges) have the temperature sensor omitted — the tool will report `IOC_TEMP_NOT_PRESENT`.
- The temperature appears to update slowly (the SAS2308 firmware likely samples it on a fixed internal interval). Polling faster than once per minute is not useful.
- x86-64 Linux only — the struct layout assumptions in the ioctl interface are pointer-size dependent.
