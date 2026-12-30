# StarMiner operations

The firmware works without an external service. **Operations** in AxeOS is called **Pilotage** in French. Change language on that page. Some diagnostic messages and protocol identifiers stay in English. Use a trusted management network. Neither the device HTTP API nor the optional history service is designed for public access.

## On the miner

1. Confirm a 12 V StarMiner marked 601a with the matching configuration and original power supply. Review [the hardware and tuning limits](AUTOTUNE.md). Never connect 12 V to a stock 5 V Gamma.
2. Open Settings to start an AutoTune profile. Operations shows the best measured J/TH and the last 48 local entries since boot. A zero efficiency in an entry means the trial did not produce a validated measurement. The estimated power ceiling can be lowered to 18–27 W. The lower of this ceiling and the profile limit applies to AutoTune. Manual operation is outside this limit. A ceiling below baseline power can stop mining.
3. Enable quiet mode immediately or set a daily interval in **UTC**. Enable time sync in Network and restart for scheduled use. Overnight intervals are supported. The immediate flag takes priority. The supported board is capped at 450 MHz in quiet mode. A daytime tune waits for a stable, cool quiet point before resuming. Choose OLED rotation, statistics, mining or Wi-Fi and optionally let the screen sleep during quiet hours. A button press wakes it.
4. The optional 601a watchdog pauses after 120 seconds of missing hashing or stale measurements while mining with work available. Investigate cooling, power, telemetry and pool connectivity before resuming. Stop a halted AutoTune session first. Nothing automatically restarts a safety stop.
5. The price field starts at an illustrative EUR 0.20/kWh. Projections use current estimated device power over 24 hours and 30 days. Annual solo odds assume constant network difficulty and the last hour's average rate. Neither includes future network changes or pool acceptance. Check energy use with a wall meter.
6. Export and import cover operating preferences only. The import stages values for review before saving. It excludes network credentials, pool accounts, the physical lock, device-specific saved tuning points and manual electrical settings. Price, language and the history URL stay in the browser.

The Settings page includes a separate OLED brightness control (10–100%, default 50%) for SSD1306, SSD1309 and SH1107. Brightness changes the controller contrast, not the ASIC power settings. Save applies the preference on the next display refresh while awake and retains it across reboots. Sleep behavior is unchanged; during a physical confirmation the contrast is raised to at least 50%. LCD and virtual displays do not expose this control. The Operations settings backup does not include brightness.

All hashrate curves use teal on either axis and in history. Live, 1-minute, 10-minute and hourly lines use solid, dotted, dashed and dash-dot strokes respectively. The temperature graphs use amber for ASIC, blue for ASIC 2 and red for VR temperature; the VR curve is dashed on the dashboard. Operations can also export a local JSON diagnostic snapshot of hardware measurements, firmware version and AutoTune state without the wallet, pool, network identifiers, confirmation code or raw logs. Review the file before sharing.

Enable the pool lock only with a working OLED and BOOT button. For changes to the lock or locked pool settings, compare the code returned for **your request** with the OLED, hold BOOT for two seconds and retry the identical request within 45 seconds. One approval covers one request. Ignore unsolicited prompts. Locked pool changes over BLE setup are rejected. This is a physical check for pool edits. Other management endpoints remain network-accessible. It cannot protect against reflashing or a compromised firmware image.

## OLED Studio

Settings > Display contains the OLED brightness and layout controls. Use the existing Sleep setting to switch off the panel; the optional screensaver instead dims it after inactivity. Night dimming uses its own UTC interval and applies only after NTP has synchronized; it does not change mining or quiet hours. Both dim levels can only lower the configured daytime brightness. Safety/connection screens, identify, block notifications and the physical confirmation bypass dimming and raise brightness to at least 50%. BOOT resets inactivity.

Select carousel pages and a 5–60 s rotation interval. Legacy fixed-page mode in Operations overrides the carousel. Graph pages use opposite monochrome colors for the background and bars, including with panel inversion. The first available reading appears on the right, followed by another every 5 s up to 16 columns. Missing values leave gaps and long interruptions reset the history. Hashrate bars scale to the observed maximum; ASIC and VR temperatures use a scale of at least 100°C. Graphs require a panel at least 64 pixels wide and 32 pixels high. On unsupported orientations the carousel falls back to available text pages. LCD and virtual displays retain their original behavior. The OLED layout is stored separately from manual settings and does not require rebooting. It is not included in the Operations preferences backup.

## Performance tuning

Use Performance profiles in Operations to edit or recall one of three numbered presets. Save stores the preset without starting a tune; Start AutoTune and Run benchmark submit the current values separately. The power target is estimated; the existing cap and the selected safety envelope always take priority. Benchmark results are volatile; export them before rebooting or running another benchmark. See [AutoTune limits and validation](AUTOTUNE.md). No external service is required.

## Optional service

Run one instance and a separate data volume per miner on a trusted LAN host with Docker Compose. Use a resolvable local address. If multicast DNS is unavailable inside Docker, set MINER_URL to the miner's LAN IP. AXEOS_ORIGIN must match the browser's scheme, hostname and port without a trailing slash. The default port binding only accepts local connections. For direct browser access set HISTORY_BIND to the server's LAN address and restrict port 9080 by firewall. CORS does not authenticate clients.

```sh
cd integrations/bridge
cp .env.example .env
chmod 600 .env
# Edit .env before starting
docker compose up -d --build
docker compose logs --tail 30 bridge
```

- Enter the bridge origin, for example `http://monitor.lan:9080`, under Operations and load the charts. The service polls the miner about every 10 seconds. SQLite retains up to 31 days. The browser requests `/history/1`, `/history/7` or `/history/30` for graphs, up to 100 recent events, observed seconds and estimated kWh. Gaps over 30 seconds are excluded from energy calculations. Use `/metrics` for Prometheus. Stop with `docker compose down` to preserve the data volume.
- Set MQTT_HOST to enable discovery. Choose a unique DEVICE_ID, a dedicated account and broker ACLs. Use MQTT_TLS=1 with the broker's TLS port and a trusted certificate. Allow discovery configuration writes for this device under `homeassistant` and publications under `starminer/<DEVICE_ID>/`. Only trusted automation clients should be able to publish commands or events.
- Commands default to disabled. To opt in set ALLOW_COMMANDS=1 and grant the bridge read permission on `starminer/<DEVICE_ID>/command`. Send a non-retained payload from `pause`, `resume`, `restart`, `eco`, `balanced`, `performance`, `off`, `quiet_on`, `quiet_off` or `check`. The latter reads the latest stable release tag, never installs it. Inspect `ack` and then `state` for the actual result. Profile changes use the same stop and resume rules as AxeOS. No raw voltages, pool credentials or arbitrary URLs are accepted.
- TELEGRAM_TOKEN and TELEGRAM_CHAT are optional. If set, the service sends event notifications to Telegram. Keep secrets in the external environment. For mobile notifications without Telegram, use the discovered MQTT event entity in a local automation and select your mobile notification action.

## Local event contract

With DEVICE_ID=starminer, the MQTT topic is `starminer/starminer/event`. The following sample represents a **local block candidate**. It does not confirm acceptance by the pool or the Bitcoin network.

```json
{"event_type":"block_found","id":"starminer-block_found-987-1","timestamp":1800000000,"boot":987,"count":1,"height":999999,"difficulty":123456789012345}
```

The detection counter is independent of the display counter. The first poll establishes a baseline. Later polls detect count increases, including across observed boot IDs. Timestamp is the bridge observation time. Height and difficulty describe the latest local detection and may be absent on older events in a batch. Polling can miss detections if the miner reboots before a poll. Events are non-retained, QoS 1, and may be redelivered. Deduplicate by id before triggering side effects. Pending events are stored locally during broker outages. Other event types include new_record, pool_changed, fault, recovered, offline, online, paused, running, thermal_warning, low_hashrate, pool_unavailable and update. The service publishes selected measurements and hashes pool details locally for change detection. It does not publish usernames or passwords.

The optional [Home Assistant package](integrations/bridge/homeassistant.example.yaml) expects the default topic and a configured MQTT integration. Adapt the topic for other device IDs. Load it as a package, validate your configuration and listen for `starminer_block_found` in Developer Tools. The example guards against consecutive duplicate IDs. Attach personal actions in Home Assistant. For irreversible actions, persist all processed IDs and verify acceptance separately.

## OTA trust and recovery

The default public pin is empty. Development builds are unsigned. The normal GitHub pull checks still apply. To require signatures, keep a P-256 private key outside this checkout, install the Python cryptography dependency and provision only its public key.

```sh
python3 -m pip install 'cryptography>=44,<51'
python3 tools/sign_ota.py pin /secure/path/public.pem
python3 tools/test_ota_signature.py
```

Review and commit only the public pin in main/ota_trust.h. Protect the release workflow and tags. Store the matching private PEM as the GitHub Actions secret OTA_SIGNING_KEY. The stable release workflow signs the app before packaging its checksum. A mismatched or incomplete pair fails signing. Bootstrap a trusted build via a verified path. After provisioning, the app checks ECDSA P-256 over SHA-256 for HTTP uploads, GitHub pulls and API partition changes. Unsigned development artifacts will be rejected. Custom web content is disabled in this mode. This is application-level verification with no eFuse changes, secure boot provisioning or guaranteed downgrade protection.

**An OTA app upload does not replace the bootloader.** Automatic rollback requires a rollback-capable bootloader, a pending verification state and a usable previous image. This build enables ESP-IDF bootloader rollback for newly built bootloaders. A pending app checks web and hardware initialization, voltage telemetry and operating state for 30–90 seconds. Missing Internet access alone is allowed. Test both a successful update and a failed boot on a spare device with serial recovery available. Do not rely on rollback on an existing board until its bootloader and previous image are verified. Use only the application esp-miner.bin for browser OTA.

## Live alerts

A bell appears in the AxeOS header when the device reports a fault, recovery mode or an active health warning. Open it for details. In Operations, use Alerts only to filter the local journal without removing entries or dismissing faults. Swarm prioritizes hardware and power faults over a paused status. The new health flags, recovery state and configured AutoTune ceiling travel in the existing system info and WebSocket responses. The optional bridge falls back to the controls endpoint on older builds. No extra service is required for local alerts.

## Fleet monitoring and recovery

On the supported 601a, Operations shows fan below 300 RPM for five active samples, supply outside 11–13 V or successive changes over 500 mV for three samples, throughput below 80% of expected for 60 samples, ASIC at 65 °C or VR at 85 °C and invalid temperature readings. Samples are at least one second apart while mining with work. These are diagnostic flags, independent of the existing hardware stops. The local journal includes preference, logo and profile changes. Automatic failback now waits for two consecutive successful primary probes. Forced fallback stays selected.

Three consecutive retained panic or watchdog resets before five minutes of stable operation leave the 601a in recovery with mining disabled. Check power and cooling, review settings and restart explicitly. RTC state may be lost on power failure. This does not replace bootloader rollback. Before switching firmware partitions, the miner attempts to save one local copy of Operations preferences in NVS. A later switch replaces the copy. Review and save the proposed settings manually. Network, credentials, wallet, lock, profiles and display configuration are excluded. Export custom profiles separately as JSON. Imports never launch a tune.

In Display, enable the optional local IPv4 QR page in rotation or upload a bright PNG or JPEG up to 1 MiB. The browser converts it to a 32×16 monochrome logo for the next boot. The QR opens the direct LAN HTTP address, so leave it off for gateway-only installations. Confirm readability on the actual display. Check BOOT wake, sleep, warning priority and revert to the built-in logo before unattended use.

Operations history adds zoom, an ASIC/VR overlay, hourly averages in UTC and sample-based J/TH by stable safety profile. Missing hours remain empty. Earlier samples lack profile tags. Results pool presets using the same safety envelope and are not controlled benchmarks. Swarm reports aggregate efficiency and alerts.

## Optional LAN services

Run the bridge from its own directory as above. Enable both ALLOW_COMMANDS=1 and ALLOW_ENERGY_CONTROL=1 to expose cap_18 through cap_27 via MQTT. These set the persistent AutoTune ceiling, never resume mining and have no effect on manual frequency. Rate-limit changes in your external controller and use a broker ACL. Keep personal rules outside the miner. The bridge publishes healthFlags, recovery, cap, input voltage, current, expected hashrate, RSSI and free heap. The health_changed event carries the bitmask documented in OpenAPI.

Set WEBHOOK_URL to an HTTPS endpoint and WEBHOOK_SECRET to a random secret of at least 32 characters to receive best-effort JSON events. Verify X-StarMiner-Signature as hex HMAC-SHA256 over X-StarMiner-Time, a dot and the exact request bytes. Reject stale timestamps and duplicate event IDs. No redirects are followed. Delivery depends on the bridge and may be delayed by a broker outage. Never commit secrets.

Run docker compose --profile docs up -d docs from integrations/bridge for a searchable read-only Swagger UI at http://127.0.0.1:9081. The repository checkout supplies the OpenAPI definition.

For optional password protection, run Caddy 2.8+ with integrations/gateway/Caddyfile on a trusted LAN host. Set MINER_SITE to a local DNS name such as miner.home.arpa, MINER_UPSTREAM to the miner LAN IP and port, and MINER_PASSWORD_HASH to the output of caddy hash-password. Validate the file with caddy validate --config integrations/gateway/Caddyfile, trust the local CA on clients, and use HTTPS as operator. Restrict direct miner access by firewall to the gateway and any trusted bridge. This authenticates proxy traffic only. Direct HTTP, mDNS and other device protocols remain outside the gateway. Do not expose the miner to the Internet. HTTPS dashboards also need HTTPS for external history. Test rejected anonymous requests, authenticated WebSockets and firmware uploads on the isolated network.

## ntfy notifications (optional external bridge)

Edit `integrations/bridge/.env` and recreate the bridge with `docker compose up -d --build bridge`. MQTT is optional. No firmware changes or miner-side credentials are needed. Topic and token remain on the bridge host. Subscribe with the ntfy mobile app, preferably on an authenticated private topic. A topic alone on a public server is not access control. Use an HTTPS server URL (root or deployment base path), a topic and an optional access token with publish rights. Local unauthenticated HTTP is available only with `NTFY_ALLOW_HTTP=1`; never send a token over HTTP. Set `NTFY_LANGUAGE=fr` for French notifications. The bridge validates configuration at startup; incorrect configuration disables ntfy while mining and the rest of the bridge continue.

Example:

```dotenv
NTFY_URL=https://ntfy.sh
NTFY_TOPIC=your-private-topic
NTFY_TOKEN=
NTFY_LANGUAGE=fr
NTFY_EVENTS=asic_temp,vr_temp,errors,low_hashrate,fan,supply,sensor,fault,recovery,pool_unavailable,offline,block_found,resolved
NTFY_DURATION_SECONDS=60
NTFY_ASIC_TEMP=65
NTFY_VR_TEMP=85
NTFY_ERROR_PERCENT=2
NTFY_HASHRATE_PERCENT=75
NTFY_POWER_W=27
```

All event names can be enabled or disabled independently in the comma-separated list. Optional events include `power` (above configured watts), `new_record`, `pool_changed` and `update` (when the existing update-check command returns a tag). Thresholds affect notifications only, never fan control, mining or safety limits. ASIC/VRM/consumption trigger at or above the configured limit, errors at or above the percentage, and hashrate when its one-minute average is below the selected percentage of expected throughput. Error/hashrate warnings wait at least five minutes of miner uptime and are suspended during tuning or when mining is paused or pools are unavailable. Thresholds must persist for the configured duration; the return-to-normal threshold includes a margin (3 °C, 0.5 percentage points for errors, 5 percentage points for hashrate, 1 W). The miner's fan, supply and sensor flags already incorporate its own validation. Report hardware faults and recovery immediately on observation, and offline after three failed polls. Enable `resolved` for clearing messages. The bridge polls approximately every 10 seconds, so timing is approximate. No repeat while a warning remains active; warning state and outgoing queue are stored in the existing SQLite volume. Alerts use the observed transition and polling can miss brief events or candidates between reboots. Block messages describe local candidates; they do not prove network acceptance or payout.

Example notification messages (illustrative values):

| Priority | Title | Message |
|---|---|---|
| 4 | StarMiner · Température ASIC élevée | 68.2 °C (seuil 65 °C) |
| 4 | StarMiner · Température VRM élevée | 89.0 °C (seuil 85 °C) |
| 4 | StarMiner · Taux d’erreurs ASIC élevé | 3.4 % (seuil 2 %) |
| 4 | StarMiner · Hashrate faible | 62.0 % (seuil 75 %) |
| 4 | StarMiner · Mineur hors ligne | Trois lectures consécutives ont échoué. |
| 5 | StarMiner · Bloc candidat trouvé ! | Candidat local, confirmation réseau à vérifier. Hauteur 950000. |
| 3 | StarMiner · Retour à la normale | Température ASIC élevée |

For a real test, after configuration run `docker compose exec bridge python ntfy_alerts.py --test`. This intentionally sends one notification to your configured topic. No test is sent automatically. The outbox retries failed sends independently of MQTT with bounded backoff; it retains up to 512 pending messages, expires routine alerts after one day and block candidates after 31 days, prioritizing higher priority messages if the queue fills. Delivery is best effort and ambiguous network failures can produce duplicates. Topic/token changes apply to pending messages as well; clear the pending ntfy queue before changing recipients if previous messages must not reach them. No wallet address, pool credentials, network identifiers or raw logs are included in ntfy messages. See [ntfy publishing documentation](https://docs.ntfy.sh/publish/).

## Native ntfy in AxeOS

Open **Settings → Notifications** on the updated miner. Enter the server root URL (for example https://ntfy.sh), a private topic and optional access token. HTTPS uses the firmware CA bundle and requires Time Sync (NTP). A self-hosted server with a publicly trusted certificate works; unauthenticated local HTTP requires explicit opt-in and cannot carry a token. Hostnames/IPv4, optional port and a deployment base path are supported. Topics and tokens are write-only in the API, stored in the notifications NVS namespace like other device credentials; do not expose the device or unencrypted management traffic to untrusted clients. Use a trusted LAN or HTTPS gateway. Changing the server clears prior credentials unless you supply replacements.

Select the events and thresholds, save, then use **Send test notification**. The test is queued asynchronously, and the status indicates success only after an HTTP 2xx response. A locked device follows the existing OLED/BOOT physical confirmation procedure: retry the identical request within 45 seconds. Mining and safety controls are not modified. No restart is required to apply notification settings.

ASIC and VRM temperatures, ASIC errors, hashrate and power have independent thresholds and hysteresis (3 °C, 0.5 percentage points, 5 percentage points and 1 W respectively). Error/hashrate checks require five minutes of active mining and are suppressed during AutoTune trials. Fan, supply and sensor events use the existing health flags; hardware faults are high priority and local candidates use maximum priority. Wi-Fi and pool outages must persist for the configured duration; the Wi-Fi alert is delayed until the network reconnects. A device without power or network cannot send an immediate offline alert. Keep the optional bridge for external offline monitoring and external release checks. Avoid configuring both publishers for the same topic/events if you don't want duplicate notifications.

The worker uses a bounded in-memory queue (12 entries), prioritizes local block candidates, retries failed deliveries with backoff, and pauses outgoing network requests when disconnected, when clocks are unsynchronized (HTTPS), during OTA or when memory is low. Pending messages are not retained across restarts or settings changes; an in-flight request may finish with its original settings. Very short events/candidates can be missed if the miner resets. Block candidates are local PoW detections, not verified network acceptance or payout. No wallet address, pool credentials or raw logs are included in ntfy payloads. Normal HTTPS delivery requires the NTP callback; early boot recovery without a synchronized clock still needs external monitoring.
