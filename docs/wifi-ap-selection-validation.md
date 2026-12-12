# Wi-Fi AP selection validation (#96)

The v1.5.0 development connection path sets `WIFI_ALL_CHANNEL_SCAN` and
`WIFI_CONNECT_AP_BY_SIGNAL` before every station connection attempt. Fast scan
can stop at the first matching AP; all-channel scan allows the driver to rank
matching candidates by signal instead. No BSSID, channel or minimum RSSI is
pinned. The driver still owns candidate eligibility and association fallback.

This changes **selection during connection/reconnection**, not continuous roaming
while a connection is usable. It does not establish a repair for the separately
reported controller-side AP-lock failure.

## What host tests establish

Run from the repository root with Python 3 and a C++17 compiler:

```bash
python3 firmware/tools/test_wifi_recovery.py
```

The runner compiles the actual Wi-Fi manager against recording Arduino/SDK
boundaries. Policy snapshots are taken when `WiFi.begin()` is called, requiring
both setters before initial connection, boot recovery-AP retries, runtime outage
retries, failed connection API calls and station-interface recreation. It also
checks that an idle connected station is not periodically scanned/reconnected,
and that deliberate empty-configuration setup does not attempt STA.

Existing checks retain deadline/backoff/timer-wrap behavior, static-IP handling,
power-save settings, AP lifecycle and TCP invalidation/authentication behavior.
These are host control-flow checks, not a simulation of radio propagation,
SDK association choices or AP authentication.

## Hardware gate — not yet qualified

Use the exact Photon 1W / XIAO ESP32-C6 build and one physical modem. Keep a
known-good app and USB recovery available before a separately authorized flash.
Identify an unchanged-version test by source revision/patch and application
SHA-256: the `v1.5.0` label alone cannot distinguish candidates.

Keep SSID/security, AP firmware/channels, modem placement, external-antenna
selection, power-save and static/DHCP configuration unchanged during the A/B
comparison. Use two 2.4 GHz APs advertising the same SSID/security with a clearly
different signal level at the modem. Controller-side RSSI is measured by the AP;
it is not interchangeable with simultaneous client-measured candidate RSSI.

Record privately for each attempt:

| Field | Observation |
|---|---|
| Build and stimulus | Source/app identity, initial boot or reconnect, deliberate AP/controller change |
| Candidates | Client-observed BSSID/channel/RSSI when available; do not assume visibility |
| Selection | Associated BSSID and client-measured `WiFi.RSSI()` after association |
| Recovery | Time to usable IP; disconnect reason and deadline/backoff logs |
| Usability | Authenticated HTTP and TCP reconnect/command response |

The normal `/api/network` response supplies `wifi_rssi_dbm`, but not the selected
BSSID or a per-candidate scan history. Record selected BSSID from controller
association records or separately authorized client-side instrumentation; do not
infer it from RSSI alone. Candidate-scan instrumentation must be recorded as a
separate diagnostic change because scanning can itself perturb association.

1. Compare the unmodified baseline and candidate over repeated initial and
   reconnect attempts; retain every attempt, not only successful selections.
2. Reject the preferred candidate while keeping another eligible same-SSID AP
   available. Confirm fallback and later recovery without a manual modem reset.
3. Remove the preferred AP after association, then restore it. Confirm bounded
   reconnect and HTTP/TCP usability. A currently healthy connection to another AP
   need not migrate back: proactive roaming is intentionally absent.
4. Reproduce the controller AP-lock failure separately. Correlate actual modem
   disconnect/deadline reasons with AP admission records. Do not call the scan
   policy a lock fix without a controlled failing baseline and passing retest.
5. Check both saved power-save settings and the intended external-antenna policy,
   plus static-IP reconnect where used; retain the existing 30-second attempt
   deadline and bounded backoff.
6. Record the duration and outcome of a sustained HTTP/TCP connectivity soak.
   Compilation or a single successful request does not establish long-term
   stability.

Keep actual SSIDs, addresses/BSSIDs, device identities, precise field timestamps,
credentials and raw controller logs out of public issue/PR attachments. Publish
only a sanitized summary with build identity, test conditions, observations and
remaining limitations. None of these physical tests is implied by host tests or
successful firmware compilation.
