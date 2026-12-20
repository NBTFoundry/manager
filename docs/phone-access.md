<!-- SPDX-License-Identifier: MPL-2.0 -->
# Phone access

A phone is accepted once: USB uses a No/Yes prompt on iDrive; Wi-Fi shows the
same six digits on the car and phone before the driver confirms. After that, package installs, updates and uninstalls
are requested with per-car P-256 signatures and confirmed on the car; declared
application settings apply without a confirmation. Packages come from files. A
phone can remember any number of cars; each car accepts four phones. The phone
never approves an action. The wire format is defined only in
[PROTOCOL.md](../PROTOCOL.md#paired-phone-http-protocol-1); the phone side is
`NBTFoundry/mobile-app`.

```mermaid
flowchart LR
  subgraph Car
    GUI["GUI<br/>pairing code · confirmations"]
    WORKER["Worker<br/>phone auth · routes · actions"]
    DOOR["Door<br/>boot listener"]
    STORE["trust/phones/<br/>NBTPHONE1 records"]
  end
  PHONE["Phone app<br/>Keystore P-256 key"] -->|"signed HTTP on wfd0"| WORKER
  PHONE -->|"wake"| DOOR
  WORKER --> STORE
  WORKER -->|"confirm on iDrive"| GUI
```

The title row's right end shows the phone's link on every screen: a phone with
USB's trident while a phone app's cable link is up (exact: its heartbeat), with
Wi-Fi's arcs for 5 minutes after a phone's last signed request over Wi-Fi (as
long as the phone app keeps the car's network without a request; the car
cannot see a phone leave its Wi-Fi), else slashed. `src/worker/phone_link.cpp`
answers it on PHONE STATUS; the door's last Wi-Fi request carries over to the
manager's opening.

## Implementation

- `src/crypto/ec_public_key.cpp`: bounded P-256 SEC1 point import and canonical
  DER ECDSA verification through OpenSSL, beside the release and package RSA
  verifier.
- `src/storage/developer_store.cpp`, `src/package/signers.cpp`: up to eight
  developer keys (`NBTDEV1` records under `trust/developers/`) a phone adds or
  removes with the driver's confirmation, and the signer each application is
  bound to (PROTOCOL.md, "Developer keys").
- `src/storage/phone_store.cpp`: up to four private `NBTPHONE1` records under
  `trust/phones/<key-id>.conf` (name, key and pairing epoch), managed by path policy
  and atomic replacement. Removing a phone on the car revokes its next signed
  request.
- `src/worker/phone_auth.cpp`, `http_auth.cpp`, `phone_api.cpp`,
  `phone_actions.cpp`, `phone_routes.cpp`: a single-use nonce pool, the exact
  request digest, routes shared with the door, streaming upload staging and
  local-only, immutable action confirmations.
- `src/gui/phone_ui.cpp`, `phone_view.cpp`: waiting, the Wi-Fi pairing code, the
  six-digit confirmation, named uninstall and paired-phone management, with the
  refusal focused. Installs go through the digest-bound review, health check and
  rollback.
- `src/worker/door.cpp`, `src/launcher/door.cpp`: the door, a listener started from
  the known-good launcher at boot, with its own lifetime lock and readiness, `wfd0`
  retry and packet-filter label. Settings writes take the application's
  transaction lock.
- `plugin/phone_runtime.cpp`, `phone_display.cpp`, `src/gui/phone_wake.cpp`:
  periodic car-data reads, the fresh-speed rule, a bounded asynchronous layer query
  and the wake marker. The plugin stays STL-free and imports no heap allocator.

## Design

- Signed requests use uncompressed SEC1 keys and DER signatures in lowercase hex,
  bounded text replies and uint64 sequences, fixed in PROTOCOL.md and in the shared
  vectors (`tests/phone-signing-vectors.tsv`).
- **Connection mode** (Settings → Pairing → Connection): Automatic,
  Wi-Fi only, USB only or Off, persisted and applied live to the worker
  and the door; see [USB phone access](usb-phone-access.md). Wi-Fi only
  leaves USB entirely to a standalone wired Android Auto; Off disables
  the phone agent's listeners without affecting installed applications.
- **Opening the manager from the phone** (from 0.15.0, on unless Settings ›
  Open from phone is off): an action the phone starts while App Manager is
  closed asks the door for a wake; the plugin opens the manager when the car
  is stopped (speed 0, read within 3 s), iDrive's surface is alone on the
  panel (no Android Auto or CarPlay), iDrive's screen is no camera view
  (contexts 692 and 1023, a `Camera` widget) and neither reverse gear nor park
  assist is on (`driving.gear` 2, `sensors.PDCStatus` 1). It goes back to the
  entry's list and then opens the entry, as the driver would, and answers the
  phone `open` only once the manager is on the panel; after 20 s without that
  it answers `busy` and sends the hidden manager away. The phone then asks the
  driver to open App Manager. Every approval stays on the car.
- The framework's car-data add/get/remove calls and the UTF-16 callback delegate
  are confirmed against the shipped libraries; get and subscription share one
  callback map. Car data is polled, because subscription intervals are debounce
  limits, not periodic delivery.
- The phone app needs Nearby Wi-Fi on Android 13 and later and Fine Location on
  Android 10–12, for joining the car's Wi-Fi only; it uses no location and scans
  for no car.
- The door is a mode of the stable launcher (`--door`), so an installation gets it
  through Install or Update (`--refresh-setup`), not through a manager slot update
  alone.

## Tests

Host tests run the real worker and door with software phone keys: pairing and local
confirmations, signature and body tampering, replay, revoked and unknown keys, the
four-phone limit, symlink rejection, staging isolation, install rollback, first
install, settings, uninstall and the wake rule. Fuzz targets cover signatures,
pairing and wake contexts. The phone app's contract test
(`NBTFoundry/mobile-app: yarn test:contract`) runs its TypeScript protocol against
the same host worker and door.

## Android USB

The worker also accepts Android USB requests while App Manager is open. Pair
through Settings → Pairing → Add Phone → USB with a Yes/No car prompt. The phone
remembers the method per car and USB never joins Wi-Fi. Unlock/consent/reconnect
and exclusive wired Android Auto ownership are described in [USB phone access](usb-phone-access.md).
