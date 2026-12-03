<!-- SPDX-License-Identifier: MPL-2.0 -->
# Audio mixer

Every application's and service's sound plays at once: one process owns the
head unit's audio output and mixes what each sends it. No capability; every
application on an SDK with the mixer client uses it without a change.

## Who runs it

- The release's `nbt-runner`, as `nbt-runner --mixer 127.0.0.1:42863`
  (the SDK's `nbt/app/audio_mix.hpp`, `src/audio_mix.cpp`).
- Each application host starts it before its application, unless it answers
  on that address, with the application's environment: the HMI's libraries
  and the manager's native audio setting (`NBT_AUDIO_CONN`, `NBT_AUDIO_A2I`),
  which it then plays through, as an application would. It runs on its own
  (its own session) and ends 30 s after its last client and hold left.
- The host holds it while its application runs (`NBTMIXH`: no output, no
  audio connection), so that an application that plays late (Android Auto,
  once a phone plays) still finds it; taken again when the mixer went away.
  A mixer of an older release refuses holds and ends as before.
- The mixer keeps the audio connection it started with. The host notes it
  (`/dev/shmem/nbt-mixer-route`); when a launch wants another (the Native
  audio setting changed), it asks the mixer to end (`NBTMIXE`, the SDK's
  `audio_mix.hpp`) and starts a new one. A mixer somebody still plays
  through stays: the change then waits until those applications stopped.
- The host names it in `NBT_AUDIO_MIXER=127.0.0.1:42863`. Without a runner (a
  bundle for an older manager) the variable is absent and the application
  opens the output itself, as before.
- `src/process/audio_mixer.cpp`.

## What it does

- 44100 Hz stereo S16, the rate A2I plays. The SDK's `AudioPcm` reports it
  as its rate; the SDK's queues resample to it.
- Each client (version 2): the mixer asks it for frames as the output takes
  them, 256 at a time (5.8 ms), so its render runs just in time. Two
  fragments are queued per client (11.6 ms); a client that left the mixer
  empty three times gets one more, four at most.
- The output queues as little as the car holds. `dev-libasound` queues a
  playback twice (`head-unit-interfaces.md`), A2I (the "media" native audio
  setting) once:

  | Level | Fragments | Through `dev-libasound` | A2I buffers | Through A2I |
  | --- | --- | --- | --- | --- |
  | 0 | 2 | 17 ms | 3 | 17 ms |
  | 1 | 3 | 29 ms | 4 | 23 ms |
  | 2 | 6 | 64 ms | 8 | 46 ms |
  | 3 | 10 | 110 ms | 16 | 93 ms |

  It starts at level 0. When the output has played three gaps within 30 s
  (the SDK's `AudioPace`), the mixer opens it again at the next level, a
  moment's silence, and keeps that level in `/dev/shmem/nbt-mixer-level`
  until the head unit starts again. Its log says so (`mixer: the output
  played gaps, level N from now on`). That file's one line is `<level>
  <gaps> <queues made longer>`, counted since the head unit started; the
  self test reads it (`manager.audio`, `self-test.md`).
- A guest keeps two fragments in its own ring (11.6 ms) and more once the
  ring ran empty; a guest built on an SDK before `6634602` keeps 23 ms.
- From a guest's render to the audio input at level 0: about 41 ms (52 ms
  for an older guest), plus what iDrive's audio adds. The emulators add
  their queue: 32 ms, up to 64 ms when frames come late.
- An older client (version 1) pushes; TCP paces it, 46 ms queued plus 4 KiB
  in its socket.
- Clients are added sample by sample and clipped; one with nothing ready
  adds silence.
- Its threads and each client's playback thread run at priority 15 (as
  NBT-AAD's audio) for up to 4 ms of every 20 ms, then at their own
  (QNX sporadic scheduling): sound keeps up under load, and a render that
  runs away cannot starve iDrive.
- The output opens with the first client and closes 3 s after the last.
  The audio connection (`0xb8`, or the native audio setting's) is wanted
  while any client wants it (`AudioPcm::set_route_wanted`).
- At most 16 clients.

**The input is the mixer's.** Through A2I ("media") the mixer shares io-amp's
`input_stereo_0` with iDrive's media player. Building the connection makes
iDrive stop that player, and its stop stops every stream on the input, the
mixer's too (car, SDK video-probe 0.0.4 and 0.0.7: silent for minutes when
USB music had been playing). The mixer never waits that out: half a second
without a free buffer and it starts the input again (`a2i: the input
stopped (another player?); starting it again`), then opens it anew after 2,
4, 8 and 16 failed writes and every 16 after, until it plays.

**The driver's music back.** The media connection takes the place of the
entertainment source playing (Bluetooth audio, USB, the radio), and iDrive
never builds that one again by itself (car, 2 Dec: Bluetooth audio stayed off
after an application's video). The mixer's route reads the connection table
the capture shim publishes (`NBT_AUDIO_TABLE`, [input-capture.md](input-capture.md))
before and after its build (`audio route 0x1d0 took the place of 0xc7`) and,
when it releases its connection for good (the output closed 3 s after the
last client), builds that one again, as iDrive builds a source the driver
picks (`0xc7, which played before it, built again`). Not when another source
has taken the connection's place since (the driver picked one in iDrive): that
choice stays.

**Standby.** With the engine off the car puts the head unit to standby after a
while: its sound system takes nothing and the audio connection is dropped,
while applications stay as they are. The mixer keeps opening its output as
above (`a2i: the output takes nothing (the car's sound off?)` after 8 failed
writes); once it plays after an outage that opening it anew did not end at
once, the mixer releases the connection and builds it again (`audio route
0x... released to build it again`). Until 0.12.0 its output ended after 50
failed writes, and an application found on screen after standby stayed
silent until it was started again.

**Voice prompts** (`NBTMIXP`, the SDK's `MixPrompts`). A navigation prompt
plays on the head unit's prompter as iDrive's own navigation speaks: the audio
focus of the navigation source (`audioconn -b 0x1a 0x1`, granted within 2 s)
and io-amp's `input_mono_0` (mono, 44100 Hz, else 48000), released 500 ms
after its last sound. Everything else in the mix is lowered by 12 dB
meanwhile (80 ms down, 500 ms back). When the focus is refused or the input
does not open, the prompt plays in the mix instead and the prompter is tried
again 30 s later (`NBT_PROMPT_EP=0`: always in the mix). A prompt ends 2 s
after its last audio or at the client's end record; the mixer answers where
it played (`D`: on the prompter, in the mix, or dropped). Before that it
reports each change of the focus (`F`: asked, held, being given back, none),
so that an application showing the car's volume can tell the steps the focus
makes from the driver's and name the navigation volume while it is held.

**The microphone** (`NBTMIXM`, for the manager's hosts: capability `mic`,
[app-bridge.md](app-bridge.md#microphone)). The mixer records io-amp's
`output_mono_AirPlayUL` (`NBT_MIC_EP`), mono 16000 Hz, while at least one
host listens, and sends each 512-byte buffer to each. Prompt and microphone
clients keep the mixer running as holds do; they never open its output.

**Its log.** The mixer writes to the manager's debug log while that is on
(lines starting `[runner]`); before 0.19.3 its lines went nowhere.

## Limits

- An application on an older SDK opens the output itself: while the mixer
  plays, that open may fail, or the two may not mix.
- Android Auto plays through the mixer in its native audio mode (the SDK's
  `nbt-asound.so`), with its voice prompts from bridge 1.16; its Bluetooth
  and A2I modes play on their own.
- A change of the native audio setting applies to applications started
  after it, once no other application or service plays (a release before
  0.5.3: 30 s after the last one stopped).
- With `media`, iDrive would switch to that source's own screen when the
  connection is built: the capture shim keeps the connection out of the
  table iDrive reads (`input-capture.md`, "The media connection"). Without
  the shim (observer build, not installed, iDrive not restarted since), the
  application falls back behind iDrive: use `interrupt`.
