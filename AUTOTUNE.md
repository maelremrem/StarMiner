# StarMiner 601a AutoTune (experimental)

Only enabled for the GammaV2 601a, one BM1370, TPS546, nominal 12 V. Verify
the physical PCB marking, original adapter rating and matching firmware
configuration before flashing. Not intended for 5 V Gamma 601.

## Verified design references

- [Manufacturer firmware release](https://github.com/ustarminer/StarMiner/releases):
  601a DC 12 V, BM1370, factory 525 MHz / 1150 mV.
- [Manufacturer tuning guidance](https://ustarminer.com/blogs/blog/bitaxe-1-2-th-upgrade):
  supported controls 400–625 MHz, up to 1250 mV (not a stability guarantee).
- This fork's `main/power/TPS546.c`: VIN warning 11 V, cutoff 10.5 V,
  overvoltage fault 14 V; TPS546 output current warning 25 A, fault 30 A.
- `main/power/power.c`: power is regulator output V × I plus a 5 W offset,
  not measured AC/DC input power. Current is ASIC regulator output, not adapter input.
- The 40 W family descriptor is not an adapter rating. Check the actual adapter label;
  this feature assumes the original 12 V / 3 A (36 W) adapter. Check real DC input
  power with a meter before unattended use.

## Conservative experimental software limits

| Profile | Start | Max | Estimated power cap |
|---|---:|---:|---:|
| Eco | 450 MHz | 500 MHz | 22 W |
| Balanced | 525 MHz | 575 MHz | 25 W |
| Performance | 525 MHz | 625 MHz | 27 W |

All profiles start at 1150 mV, lower in 10 mV increments down to 1060 mV
after increasing frequency by 25 MHz steps. During tuning and while holding the result,
fan demand tracks both ASIC and regulator temperature, with a 55% floor
(40% during quiet hours) and 100% on critical faults. Each candidate gets
60 s of settling and 120 s of observation with a
minimum of 95% of expected mean hashrate and mean ASIC errors at or below 0.1%.
A validated point is short-term evidence only, not a 24-hour stability guarantee.

Soft thresholds: 65°C ASIC, 85°C VRM, profile estimated power limit.
Hard stop: 70°C ASIC, 90°C VRM, 11–13 V input, 950–1200 mV measured core,
22 A regulator output, 28 W estimated power, invalid critical telemetry.
These are intentionally conservative software thresholds, not manufacturer
absolute ratings. Telemetry gaps, fan stall, actual frequency/voltage mismatch,
low hashrate or ASIC errors reject the candidate. A recoverable failure restores
the last validated point and revalidates it. A hard fault, unsafe rollback or
failed rollback pauses mining; fan goes to 100%. Existing TPS546 fault handling
is retained. No automatic retry after a shutdown.

## Operation

Settings > AutoTune. Select a profile; stop first to switch profiles.
Requires mining, initialized counters and valid telemetry, manual settings in
400–625 MHz / 1060–1150 mV. Stop pauses mining; manually resume to return to
the saved settings. After a safety stop investigate temperatures, power and fan,
then stop AutoTune and manually resume. The manual frequency/voltage in NVS are
never overwritten by tuning; power cycle restores the previous manual settings.
The [Operations page](OPERATIONS.md) can tighten the profile power cap. By default
a completed sweep revalidates the point with the lowest measured J/TH. A failed
trial still uses the last safe point. After 24 continuous hours at a stable
daytime point, the firmware can save one point per profile separately in NVS.
Reusing it requires an explicit recall and a new validation. The trial log is
volatile. Pool interruptions, update or manual
configuration changes cancel the active tune and pause mining.

API: PATCH /api/system with only {"autoTune":"eco"} (or "balanced",
"performance", "off"), then GET /api/system/info for autoTune status.
The original network authorization applies. Other settings writes through
this endpoint are blocked while a tuning session is active.

## Performance modes (v1.1.0)

Operations > Performance profiles offers three numbered persistent presets. Each selects an existing safety envelope, a maximum frequency (25 MHz steps), a minimum voltage (10 mV steps), a target of 18 W up to the envelope cap and optional adaptive thermal headroom. The existing operating cap and quiet limit still apply. The original profiles, manual NVS settings and 24-hour saved points are unchanged. Advanced sessions always start from 400 MHz / 1150 mV; they never overwrite the existing saved stable points.

Power Target is an **estimated device-power goal**, not a guaranteed input-power cap. The controller avoids increasing frequency when average power is within 1 W of the target. After settling, 15 consecutive valid samples above target + 0.5 W reduce frequency by 25 MHz and require a new validation. At 400 MHz an unattainable target pauses mining instead of increasing power. All original soft and hard limits are evaluated first, including existing unsafe-rollback checks. A lowered point discards the higher rollback point. With thermal adaptation enabled, 15 consecutive valid samples at or above 62°C ASIC or 82°C VRM trigger the same downward step when possible. This uses actual chip/VR readings as thermal headroom, not a separate ambient sensor. Once derated, the session holds the lower validated point; it does not automatically increase frequency again. Quiet-mode transitions never restore a higher advanced point automatically.

Benchmark runs the same bounded sweep with the selected options and stores at most 24 validated windows in RAM: MHz, mV, mean estimated watts, GH/s, error percentage and J/TH. Results are exportable locally as JSON; the best measured J/TH is informational, not automatically reapplied. On completion mining holds the last validated point, subject to all protections and further downward adaptation. Failures can terminate the sweep; a quiet-mode transition aborts the benchmark and revalidates the current or reduced point. Stop pauses mining; resume manually to restore manual NVS settings. Results reset on reboot or the next accepted benchmark.

The existing /api/system/controls endpoint accepts one action at a time: performanceStart, benchmarkStart, or performanceSave. Each takes an object with integer profile (1–3), maxMHz, minMv, target, adaptive (0/1); performanceSave additionally requires slot (1–3). Values are validated against the chosen envelope in firmware. GET returns performance profiles, current advanced options, benchmark state and results. Network restrictions and OTA write blocking remain in effect. The profile store is independent of the existing settings blob; invalid stored presets fall back to bounded defaults.

## Validation

Host state-machine test:
```sh
gcc -std=c11 -Wall -Wextra -Werror -Imain/tasks tests/autotune_test.c -lm -o /tmp/autotune-test
/tmp/autotune-test
```

ESP-IDF and AxeOS build via existing Build Firmware workflow. On physical hardware,
verify actual board and adapter, recovery/pause, fan, thermal readings, voltage
and current with a meter, all profiles, pool disconnect, API rejection,
manual resume, reboot during a trial, and a 24h run. Do not ship an automatic
OTA release before this validation. No pool or wallet values are supplied.
