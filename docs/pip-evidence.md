<!-- SPDX-License-Identifier: MPL-2.0 -->
# Factory PiP research

The [PiP driver](../src/kombi/factory/) builds navigation messages from
Manager's typed Guidance models. Building and running the driver requires
no route template, Android Auto checkout or vehicle recordings.

## How we chose the messages

The offline comparison selected the 15 unique recordings classified as
factory navigation in the owner's G30 capture inventory. It excluded demo,
Android Auto and simulation traffic. The recordings contain 4,120 B006
requests. All used controller handle 200. No controller creation was present
in that sample.

The [new encoder](../src/kombi/factory/guidance.cpp) shares
[the typed field writer](../include/nbt/process/guidance_body.hpp) with
Manager's existing text and turn driver. Its starting point was
[NBTFoundry Manager d085666](https://github.com/NBTFoundry/manager/blob/d0856663226717adf79935b24351ce8f200ebac1/src/process/display_ip.cpp).
Model IDs use index zero. The comparison below matched both the method and
the entire request body, including the handle. A match means the request
occurred individually in the recordings. The sequence itself is synthetic.

| Operation | B006 method | Model type | Bytes | Identical factory requests |
| --- | ---: | ---: | ---: | ---: |
| Check picture resource | 2 | 2 | 9 | 215 |
| Describe 800 × 480 picture | 3 | 2 | 28 | 201 |
| Prepare guidance | 9 | 33 | 59 | 4 |
| Trip with no destination | 9 | 17 | 73 | 0 |
| Distance thresholds | 10 | 34 | 59 | 2 |
| Detail with picture reference | 11 | 7 | 71 | 2 |
| Empty distance label | 10 | 29 | 57 | 0 |
| Maneuver with no arrow | 10 | 15 | 62 | 0 |
| Single maneuver list | 12 | 32 | 46 | 14 |
| Publish | 4 | — | 4 | 727 |
| Show | 9 | 33 | 59 | 3 |
| Detach picture | 11 | 7 | 71 | 22 |
| End with maneuver reference (state 7) | 9 | 33 | 59 | 1 |
| Stop (state 5) | 9 | 33 | 59 | 4 |
| Idle (state 0) | 9 | 33 | 59 | 4 |
| Empty list | 12 | 32 | 42 | 4 |
| Publish | 4 | — | 4 | 727 |
| Clear destination | 9 | 17 | 75 | 0 |

Fourteen of the 18 steps have a byte-for-byte match in the sample. Both
publish steps send the same message. The earlier comparison covered 16
steps and found 13 matches. Adding state 7 and the final destination
accounts for the difference. Four steps need explanation.

* **Trip.** The 993 type-17 records share a length-prefixed UTF-16 field
  and a 33-byte suffix. The suffix starts with 00 FF and 23 zero bytes.
  Its last eight bytes vary. Send an empty string, zero numeric fields
  and zeroes for the variable suffix. The meanings of those last bytes
  remain unconfirmed. Skipping this model left the display blank even when
  the receiver acknowledged the requests.
* **Distance.** Use Manager's existing empty-distance representation.
  Leave the text and final words empty. The first value is 255, observed
  on the car. A trial with 100 left a spurious bar on the G30 HUD.
* **Maneuver.** Use Manager's neutral direction and omit the road reference.
  Retain links to the threshold, graphic and distance models. Type 7 points
  to the picture at payload offset 35. The car's observed thresholds
  10000, 700, 320, 50 are one working set. They are not universal limits.
* **Clear destination.** This is Manager's existing 75-byte destination
  message. It differs from the 73-byte trip at setup. No complete match
  was found among the 993 recorded type-17 requests. At handle 200, all
  six requests after the unlink match Manager 0.57.1 byte for byte.

The owner’s G30 decomposition for GSS 005.010.007 ties the detail ID
comparison at 0x431d86 to the reference read at 0x431ee0. The distance
observer and navigation-level update at 0x4317c6 explain why a resource
description alone cannot start capture. The retained replay checks six
model cases, 13 HMI cases, ten sink cases, nine widget cases and six
frame-refresh cases. These are local observations on one software family.

On a normal stop, the driver first sends the same detail with the graphic
reference unset. This field value occurred in 62
of the 65 type-7 records. Without detaching it, a subsequent request could
succeed while the display stayed blank. The driver then follows Manager's
complete stop. State 7 still refers to maneuver 15. States 5 and 0,
an empty maneuver list, publish and the cleared destination follow in that
order. Both drivers use the same encoder. The sequence follows
[Manager's in-car fix](https://github.com/NBTFoundry/manager/commit/735ddbb4315bd914fd4ba8f9ea146515de679d1e).
The picture path still needs its own in-car test.

A changed B009 selection ends the old session, even during setup. Once
observed, it rules out further posts and cancellation on that connection.
A missed reply to an owned end follows
[the recovery rules](hud-bridge.md#stopping-and-recovering-pip).
The controller is shared. A successful resource lookup alone cannot
establish that the route is idle.

## Controller startup

The driver checks the picture resource on handle 200 before creating a
controller. Availability zero and one are both valid replies. The resource
can remain registered while navigation is idle. No timeout, unknown error
or wrong request ID permits a create.

In a cold G30 emulator the resource check returned a header-only error
with type 0x81 and code 0x21. For that specific matched response, G30 tries
one create and checks the returned handle. The separate method-1 handshake
comes from the local service and firmware analysis, outside the 15-capture
comparison. J29 only attaches to the existing session.

The GSS service checks the active byte and configured handle at 0x3521ae.
Code 0x21 can also mean the controller has a different handle. Repeating
create on an active session can reset the factory graph. A nonstandard
controller, a race with factory guidance, or another producer outside the
bridge remains a bench-test risk.

## Display and transport evidence

The November 14 and 16 G30 factory captures established the 800 × 480
backing surface, the two sink choices and their completion messages.
The image starts on row one. Row zero contains the picture counter,
plane, configuration and context. Values 4001 and 4002 are observed
profiles. Configuration and context can vary. The J29 460 × 237 selection
was checked separately in HMIEmu. The car chooses the destination.

The QNX window uses Manager's Screen ABI and the owner’s private-window
bench observations. It requires two managed displays, the expected
secondary geometry, a private window and checked buffer properties. There
is no fallback to the primary display or the factory navigation window.
Manager must have its separately provisioned source address and a fresh
parked-state decision from the matching plugin.

## HMIEmu check with the full stop

With Manager based on 0.57.1, the loopback bench ran two sessions each on
G30 HUD, G30 cluster and J29 cluster (board `0000476D` with HUD navigation
enabled). The G30 HUD used the local overlay correction described in
[the HUD bridge](hud-bridge.md). The bench supplied a parked fixture and
a test client implementing the video extension.

All 204 synthetic content posts matched the expected pixels. Two
screenshots per session had correlations of at least 0.9966 with the
expected crops. The sampled regions returned to baseline after all five
normal stops. The G30 HUD handoff sent no blank. Both J29 sessions left
the HUD unchanged. In the first J29 session the bench brought up the
controller after the initial refusal, then submitted a fresh frame.
These checks cover the queue, driver and simulated Screen. The simulator
release gate and an in-car test remain separate.

## Historical HMIEmu results

These measurements used the original five-message picture stop. They do
not establish that the revised stop works in a car.

| Receiver | Sessions | Result |
| --- | ---: | --- |
| G30 HUD | 2 | Started on an existing controller. The first stop cleared the HUD. Restart displayed the image and a subsequent handoff sent no blank. |
| G30 cluster | 3 | Started with an inactive controller and restarted twice. Each normal stop restored the baseline. |
| Supra J29 cluster | 2 | Reused the existing controller. Both sessions displayed and cleared. Enabling HUD guidance left PiP in the cluster. |

Across these sessions 238 content posts matched the two synthetic source
patterns byte for byte. Six normal stops each produced one blank post. The
handoff produced none. The receiver check sampled both patterns per session.
It compared the interior of the HUD image to avoid its edge mask, and the
scaled cluster crops to account for the firmware's fit. The lowest observed
correlation was 0.9966. This is a sample of the rendered images. It does
not measure real-time delivery of every frame.

The four-message stop cleared the first picture but sometimes left a second
session blank on an already initialized controller. The tested five-message
stop also unlinks the picture. The additional record matches 22 factory
requests, although its placement at the start of teardown is a design choice.

### Supra J29 cluster routing

A separate check on Toyota software `006.001.002` covered both APIX variants.
Board `0000476C` has no HUD. Board `0000476D` has a HUD and ran with HUD
navigation enabled. Both selected the 460 × 237 cluster. Each accepted
native frames and the SDK's auto-fit canvas. The five sessions produced
170 matching Screen posts and five clean stops. In the HUD-equipped runs,
the HUD screenshots for both patterns matched the HUD after stop.

On the first `0000476D` start, the cluster offered video before the factory
guidance controller was ready. Manager kept PiP closed. After the bench
started the controller, the same app submitted a fresh frame and the
cluster displayed it. Manager never creates a controller on J29. These
results cover the APIX configurations only.

## Simulated driving

A separate HMIEmu replay used speed input 62 and CDS gear 8, with PDC and
factory guidance inactive. The harness fed those values through the plugin's
condition logic and the renderer's vehicle state reader. It ran the SDK
client, HUD queue and PiP driver for the G30 HUD, G30 cluster and J29 cluster.
Each target received 34 map and drawing posts and 34 native video posts.
All 204 content posts matched the supplied patterns. The sampled display
region returned to baseline after each stop. With HUD navigation enabled,
the sampled J29 windshield stayed unchanged. This measures the rendering
path with simulated inputs. No moving car was involved.

## Limits

The experiments use the SDK client, Manager's HUD queue, the picture
driver, loopback SOME/IP and a simulated Screen API. The playback harness
supplies vehicle data and forwards the posted frames to HMIEmu.
Firmware, traces, private labels and screenshots stay outside this repo.
The G30 HUD replay uses the local overlay-clear correction described in
[the HUD bridge](hud-bridge.md). Verify real Screen ownership, network
configuration, factory takeover and stop behavior on a stationary bench
before relying on the result.
