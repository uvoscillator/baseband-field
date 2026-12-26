# Baseband Field

**A modular for the radio spectrum**, a plugin for [VCV Rack 2](https://vcvrack.com).

**Free and open source, now and after the beta.** No paid version, no locked modules. The license is GPL-3.0, so it stays open.

## Download and install
### The easy way: VCV Library
Open the [Baseband Field page](https://library.vcvrack.com/BasebandField) in the VCV Library, log in to your free VCV account and add the plugin. Then log in in Rack too, choose **Library → Update all** and restart Rack. Updates arrive the same way. The Library may be a version behind this page.

### By hand
**1. Get [VCV Rack 2](https://vcvrack.com/Rack)**, the free one is enough. Open it once.

**2. Download Baseband Field 2.7.2:**

| Your computer | File |
|---|---|
| Windows | [win-x64](https://github.com/uvoscillator/baseband-field/releases/download/v2.7.2/BasebandField-2.7.2-win-x64.vcvplugin) |
| Mac with an Apple chip (M1 and later) | [mac-arm64](https://github.com/uvoscillator/baseband-field/releases/download/v2.7.2/BasebandField-2.7.2-mac-arm64.vcvplugin) |
| Mac with an Intel chip | [mac-x64](https://github.com/uvoscillator/baseband-field/releases/download/v2.7.2/BasebandField-2.7.2-mac-x64.vcvplugin) |
| Linux | [lin-x64](https://github.com/uvoscillator/baseband-field/releases/download/v2.7.2/BasebandField-2.7.2-lin-x64.vcvplugin) |

Not sure which Mac you have? Apple menu → About This Mac.

**3. Put the file in place.** In Rack choose **Help → Open user folder** and drop the file into the `plugins-...` folder there. Do not unpack it.

**4. Restart Rack** and set **Engine → Sample rate → 384 kHz**. Right-click an empty place in the rack and search for Baseband.

**5. Open a patch:** File → Open, folder `plugins-.../BasebandField/patches`. Start with `mesh-new-york.vcv`, a real ether from a performance, then `night-ether.vcv`, which plays by itself.

Stuck, or made something? Come to the [discussions](https://github.com/uvoscillator/baseband-field/discussions). Bugs and manual corrections go to the [issues](https://github.com/uvoscillator/baseband-field/issues).

## What it is
Spectrum here is a place, not a process: every cable carries a slice of radio band that you can tune, fill and transmit. Stations, combs, noise and sweeps live in it side by side. The modules shift this slice, mix it, draw it and cut sound out of it.

Manuals with pictures of every module and patch: [English](Baseband-Field-manual-EN.pdf), [Russian](Baseband-Field-manual-RU.pdf).

If you know [GNU Radio](https://www.gnuradio.org), you already know how this works: a cable is a complex stream, a patch is a flowgraph. If you don't, this is a playable way in. Baseband Field is not affiliated with GNU Radio and contains none of its code.

## Building on a Mac
1. Install VCV Rack 2, open it once and close it.
2. In Terminal type `bash ` (with a space), drag `install-mac.command` into the window and press Enter. The log goes to `install-log.txt`.
3. In Rack set **Engine → Sample rate → 384 kHz**, choose your device in the Audio module and open `patches/waterfall.vcv` or `patches/voice-on-air.vcv`.

With the [Rack SDK](https://vcvrack.com/manual/Building) it builds in the usual way: `RACK_DIR=<sdk> make install`. FL2000 on Windows has no bridge script yet.

## The standard
- One polyphonic cable is one TRS cord: channel 1 = I (tip), channel 2 = Q (ring). Full scale is ±5 V.
- Frequency is 1 V = 30 kHz on every module. A semitone is then 2.5 kHz and a fourth is 12.5 kHz, so a note quantizer becomes a radio channel grid.
- The ether runs from minus half to plus half of the Engine sample rate: ±192 kHz at 384, ±384 kHz at 768. Frequency knobs follow it. Saved frequencies never change.
- Jacks: teal is IQ, orange is CV, white is audio, pink is gates. Round is an input, square is an output. A new cable takes the colour of the jack it is pulled from (right-click a jack to switch this off).

## Modules
| | |
|---|---|
| **Ether** | plays IQ WAV recordings of any length; comes with a [real one](ethers/README.md) and a test ether |
| **Field Osc** | draws in the spectrum: comb, swarm, chirp, endless glide, moire, complex FM, your own formula, noise |
| **Waterfall** | shows the ether, the cursor tunes the receiver |
| **QLO, Shift, Detector** | oscillator, frequency shifter, window with AM / FM / USB / LSB |
| **Lock, Scan, Steps** | hold a drifting station, travel along the band, step through eight stations |
| **IQ Scope** | I against Q |
| **Transmitter, Mixer, Spiral** | put sound on the air, mix four ethers, delay with a shift on every repeat |
| **Sink** | to a WAV file, an FL2000 adapter or a Red Pitaya |
| **Orbit, VCA, Glide, Envelope, Cal, TRS** | utilities that think in kilohertz |

## Sink and real radio
- **File**: 16-bit stereo WAV, I left and Q right, 333333 Hz by default. Files over 4 GB are written as RF64.
- **FL2000**: run `fl2000-bridge.command`, then press Transmit. It needs `fl2k_file` from [osmo-fl2k](https://osmocom.org/projects/osmo-fl2k/wiki), which is a separate program. So far tested only on a simulation.
- **Red Pitaya**: Pavel Demin's image, sdr_transceiver application.
- A patch always opens silent. Transmission starts only when you press the button. Transmitting through an antenna may need a license where you live.

## Code
`src/dsp_iq.hpp`, `osc_engine.hpp`, `util_dsp.hpp` and `formula.hpp` do not depend on Rack: plain C++11, ready to be used elsewhere. Tests are in `tests`.

## Who made it
Idea, choice of modules, decisions and testing: Sergei Komarov. The code and the manual were generated by Claude, a model made by Anthropic, in conversation with him.

## License
[GPL-3.0-or-later](LICENSE). `src/stb_image.h` by Sean Barrett and contributors is in the public domain or under the MIT license, at your choice. The recordings in [`ethers`](ethers/README.md) are © Sergei Komarov and Lidiia Griaznova, CC BY 4.0.
