# Testing sas2308_temp on Proxmox VE 9

## Prerequisites

Run every command as root (or prefix with `sudo`).

---

## 1. Verify the driver is loaded and the device exists

```bash
lsmod | grep mpt3sas
```
Expected: a line like `mpt3sas  438272  0` (or non-zero use count if the HBA has attached drives).

```bash
ls -l /dev/mpt3sasctl
```
Expected: `crw------- 1 root root 10, 56 ... /dev/mpt3sasctl`

If the device is missing but the driver is loaded, it may be at a numbered path:
```bash
ls /dev/mpt*
```

---

## 2. Confirm the SAS2308 is visible to the kernel

```bash
lspci | grep -i sas
```
Expected output should include something like:
```
01:00.0 Serial Attached SCSI controller: Broadcom / LSI SAS2308 PCI-Express Fusion-MPT SAS-2 (rev 05)
```

```bash
dmesg | grep mpt3sas | head -20
```
Look for lines mentioning `ioc0`, firmware version, and `IOCCapabilities`. The firmware version string (e.g. `Phase20`) confirms the firmware build. IOUnitPage7 temperature support requires firmware from roughly 2017 onwards.

---

## 3. Dry-run with strace to verify the ioctl is being issued

```bash
strace -e ioctl ./sas2308_temp 2>&1 | head -30
```
Expected: you should see two `ioctl(fd, 0xc054..., ...)` calls for MPT3IOCINFO (probe loop) and two calls for MPT3COMMAND (PAGE_HEADER + READ_CURRENT). The exact ioctl numbers are:

| ioctl         | number (x86_64) |
|---------------|-----------------|
| MPT3IOCINFO   | `0xc05c4c11`    |
| MPT3COMMAND   | `0xc04c4c14`    |

The `strace` output will show `= 0` for each successful ioctl.

---

## 4. Run the tool

```bash
./sas2308_temp
```
Expected (healthy 2308 under light load):
```
IOC Temperature: 52 C
```
Normal idle temperature range: **30–60 °C**. Under heavy I/O: up to **75 °C**. Above 85 °C indicates a cooling problem.

```bash
./sas2308_temp --json
```
Expected:
```json
{"temp_c": 52}
```

With an explicit device path:
```bash
./sas2308_temp --json /dev/mpt3sasctl
```

---

## 5. Exit code check

```bash
./sas2308_temp; echo "exit code: $?"
```
- `0` — success
- `1` — usage error or out of memory
- `2` — device open / IOC probe failure
- `3` — MPI firmware error

---

## 6. Sanity-check the value against sysfs thermal (if available)

```bash
cat /sys/class/thermal/thermal_zone*/temp 2>/dev/null | awk '{print $1/1000 " C"}'
```
The SAS2308 is not typically in the thermal subsystem, but the value should be in a plausible range relative to CPU/system temps.

---

## Diagnostic fallback: if ioctl returns -EINVAL or IOCStatus is non-zero

The tool automatically dumps the reply frame in hex when the IOC returns a non-success status. Paste that hex output (prefixed with the IOCStatus code) and the dmesg fragment into a bug report or support thread.

```bash
./sas2308_temp 2>&1 | tee /tmp/sas2308_debug.txt
dmesg | grep -E 'mpt3sas|sas2308' | tee -a /tmp/sas2308_debug.txt
```

### Common error causes

| Symptom | Likely cause |
|---------|--------------|
| `device not found` | `mpt3sas` not loaded; try `modprobe mpt3sas` |
| `permission denied` | not running as root |
| `no IOC responded` | HBA not present or driver mismatch |
| IOCStatus `0x0022` (INVALID_PAGE) | Firmware too old, does not implement IOUnitPage7 |
| IOCStatus `0x0020` (INVALID_ACTION) | Driver version mismatch; try updating firmware |
| `IOC_TEMP_NOT_PRESENT` | SAS2308 in this board SKU has no temperature sensor wired |

---

## Integration with cron / MQTT

Once the tool works, a minimal cron + mosquitto_pub pipeline:

```bash
# /etc/cron.d/sas2308_temp
* * * * * root /usr/local/bin/sas2308_temp --json | \
    mosquitto_pub -h mqtt.lan -t sensors/sas2308/temp -s
```

Or for Home Assistant MQTT discovery, add a `retain` flag and configure a `sensor` entity pointed at `sensors/sas2308/temp` with `value_template: "{{ value_json.temp_c }}"`.
