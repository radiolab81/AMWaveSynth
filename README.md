# AMWaveSynth (AM and AM-Stereo)

### Wave synthesizer for long- and mediumwave 

![alt text](https://github.com/radiolab81/AMWaveSynth/blob/main/www/AMWaveSynth_rect.jpg "Logo Title Text 1")

The AMWaveSynth is an environment for generating multiple parallel running AM or AM-Stereo (Motorola C-QUAM) radiostations for transmission via an SDR.

The AMWaveSynth receives the modulation signal as PCM samples over UDP ports (1234 and above), the RF signal containing all radio stations is available as a data stream on port 12345 for further processing or transmission with an SDR transmitter such as the FL2K-device.

### 📻 Sister Projects & Related Hardware

If you are looking for specialized versions of the AM Wave Synthesizer, check out these related projects:

* **[HDRadio_AMWaveSynth](https://github.com/radiolab81/HDRadio_AMWaveSynth)** — US Hybrid Digital (IBOC / HD Radio) implementation for Medium Wave AM broadcasting. Generates hybrid analog/digital AM signals with embedded subcarriers and digital audio streams.
* **[FPGA_AMWaveSynth](https://github.com/radiolab81/FPGA_AMWaveSynth)** — FPGA-accelerated hardware implementation of the multi-station AM synthesizer. Offloads DSP processing directly to FPGA logic for high performance, low-latency, and standalone RF generation.

### Usage of AMWaveSynth

There are two versions of the modulator as a console program: one for a medium NCO-samplerate of 2.5 MSPS (mainly for supplying longwave radio and RF wirecast receivers (Biennophone/TD-HF/Filodiffusione), the lower medium wave range is also reached) and a 5-MSPS NCO version for the entire frequency range up to 2.5 MHz.

The modulator is used as follows:

```
Nutzung: ./am_modulator [-b bits] [-s msps] [-n snr_db] [-T] <port1:freq1> <port2:freq2 ...
Optionen:
  -b <bits> : 8 (Default), 10, 12, 14, 16 Bit Skalierung
  -s <msps> : Ausgangs-Samplerate in MSPS (5, 10 (Default), 12.5, 25)
  -n <dB>   : Rauschteppich beim Start (SNR eines Traegers in 9 kHz); Laufzeit-Steuerung per UDP Port 8890
  -T        : Rauschteppich mit P.372-Neigung (SNR gilt bei 1 MHz, tiefer mehr Rauschen) statt weiss
Beispiele:
  Default : ./am_modulator 1234:603000 1235:828000
  Erweitert: ./am_modulator -b 16 -s 25.0 1234:603000 1235:82800
````


Audiostream (8Bit,25kSPS) from port 1234 is AM modulated on 603kHz, a 2nd station with audio from port 1235 will be generated on 828 kHz....      

RF out is fixed on port 12345 with 10 MSPS and can be transmitted using fl2k_tcp, for example:

`fl2k_tcp -a 127.0.0.1 -p 12345 -s 10000000`


### C-QUAM stereo stations (Motorola) 

Besides plain AM stations, the modulators can generate C-QUAM stereo stations. Append `:q` to the channel definition:

```
./am_modulator 1234:603000 1235:828000:q      # 603 kHz = AM mono, 828 kHz = C-QUAM stereo
```

A C-QUAM channel expects **interleaved 8 bit stereo (L/R, 25 kSPS per channel)** on its UDP port:

`ffmpeg -re -i URL_station  -af "lowpass=f=4500, volume=0.8, acompressor=threshold=-10dB:ratio=4"   -f u8 -ar 25000 -ac 2 udp://127.0.0.1:1235 &`

The transmitted signal is `I * cos(wt + atan2(Q, I))` with `I = 1 + L + R` (envelope, so every mono AM receiver still plays L+R) and `Q = L - R` plus the 25 Hz stereo pilot tone (5 %). The modulation depth is the same as for AM channels, so the RF headroom stays unchanged and the cost per C-QUAM channel in the RF loop is one additional integer addition.
AM and C-QUAM channels can be mixed freely.

`python3 test_cquam.py ./am_modulator [-b bits] [-s msps] [-g gain]` runs a self test (any DAC width 8-16 bit / sample rate) with a reference decoder (envelope = mono compatibility, I/Q detection = channel separation, 25 Hz pilot level); needs numpy and scipy.

In the GUIs (`amtxgui.py`, `amtxgui_fltk`) the column *Mode* (AM / C-QUAM) selects the modulation per station. CSV files get an optional 5th column `Modus`/`Mode`; older CSV files without it are loaded as AM. `start_sender.sh` accepts an optional 5th argument per station: `FREQ BW URL PORT [AM|CQUAM]`.

Audio modulation for plain AM stations can be created with programs like ffmpeg in the same way as C-QUAM stations but with `-ac 1` option:

`ffmpeg -re -i URL_station_1  -af "lowpass=f=4500, volume=0.8, acompressor=threshold=-10dB:ratio=4"   -f u8 -ar 25000 -ac 1 udp://127.0.0.1:1234 &`

`ffmpeg -re -i URL station_2  -af "lowpass=f=4500, volume=0.8, acompressor=threshold=-10dB:ratio=4"   -f u8 -ar 25000 -ac 1 udp://127.0.0.1:1235 &`


Additionally, there is a multilingual PythonTK user interface for controlling the entire transmission process. Radiostations can be configured by specifying the frequency, audio bandwidth, and playback source (local/remote URL) and mode (AM/C-QUAM).

![UI1](https://github.com/radiolab81/AMWaveSynth/blob/main/www/UI.jpg "Logo Title Text 1")

Stations can be aligned according to specific rf wave plans.

![UI2](https://github.com/radiolab81/AMWaveSynth/blob/main/www/UI2.jpg "Logo Title Text 1")

Predefined internet radio stations can be selected via a built-in station database (stations.db).

![UI3](https://github.com/radiolab81/AMWaveSynth/blob/main/www/UI3.jpg "Logo Title Text 1")

Multiple complete configured broadcasting landscapes can be mapped as a CSV file, imported and exported.

![UI4](https://github.com/radiolab81/AMWaveSynth/blob/main/www/modulator_debug.jpg "Logo Title Text 1")

Audio source gain (AGC controlled) and RF-DAC saturation is visible in the modulator console during transmission. The modulator can be easily switched to 10-16 bit wide RF-DACs. This would easily enable transmissions via STEMLab, Adalm2000, and other DACs (R2R ladder) or to the smisdr and parlioSDR project (https://github.com/radiolab81/smisdr and https://github.com/radiolab81/parlioSDR)

see start_sender.sh for configuration 
```console
# ************ SDR Settings ******************
SDR_DAC_BITS=${SDR_DAC_BITS:-8}
SDR_SAMPLERATE=${SDR_SAMPLERATE:-10.0}
SDR_IP=${SDR_IP:-127.0.0.1}
SDR_PORT=${SDR_PORT:-1234}
SDR_REMOTE_FL2k=${SDR_REMOTE_FL2k:-false}
SDR_DAC_UNSIGNED=${SDR_DAC_UNSIGNED:-false}   # true = Offset-Binaer (0..2^bits-1) fuer R2R-DACs; false = signed (fl2k_tcp)
# ************ SDR Settings ******************
```
## Benchmarks 

~~### (liquid-dsp version):    `./build_modulators.sh`~~

| CPU/RAM       | 2.5MSPS LW/lower BC band | 5MSPS full 2.5MHz rf spectrum  |
| ------------- |:-------------:| -----:|
| Core2Duo/8GB  | 8-10 live stations | 5-6 live stations |
| Core3i 1st gen/4GB| 11-13 live stations  |  8-10 live stations |

~~Update: In addition to the liquid-dsp version, there is now a 2.5/5 MSPS version that primarily works with 32-bit integers, providing a significant boost in terms of the number of radio stations that can be created, even on older CPUs ! This version also supports various sampling rates and bit resolutions and sferics injection.~~

Update: The “liquid-dsp” version is no longer in use and is no longer available in this branch!


### (32bit Integer - version): `./build_modulators_int.sh`
| CPU/RAM       | 2.5MSPS LW/lower BC band | 5MSPS full 2.5MHz rf spectrum  |
| ------------- |:-------------:| -----:|
| Core2Duo/8GB  | 20+ no problems ...| <---|
| Core3i 1st gen/4GB| uncountable ;-) ...| <--- |

![PERF32](https://github.com/radiolab81/AMWaveSynth/blob/main/www/int32versionperf.jpg "Logo Title Text 1")

An entire long and medium wave band, generated in real-time on Intel Core2Duo and transmitted by osmo-fl2k, with almost no cost to the CPU.

![PERF322](https://github.com/radiolab81/AMWaveSynth/blob/main/www/int32versionperf2.jpg "Logo Title Text 1")
![PERF323](https://github.com/radiolab81/AMWaveSynth/blob/main/www/cpu.jpg "Logo Title Text 1")

It is possible to pollute the entire generated RF band with Sferics. This can be initiated using external simulation tools via port 8889; The included Python script sferics_generator.py enables easy simulation of such thunderstorm disturbances.

Sferics interface: one UDP packet per discharge on port 8889, format `<amp>:<decay_ms>` (e.g. `800:2.5`). `amp` is the initial burst amplitude (limited to 60000), `decay_ms` is the time until the envelope has decayed to 1 % (-40 dB), independent of the NCO sample rate. `sferics_generator.py -m 1..4` selects a profile (quiet ... severe), `-r <factor>` scales the flash rate. The profiles model single strokes of roughly 0.4-8 ms with occasional longer-ringing clusters, Poisson-distributed flashes and log-normal amplitudes; all values are design assumptions, not measurements. The modulator holds only one pending trigger, which is read at chunk boundaries, so strokes closer than roughly 100 ms may merge into one burst.

![SFERICS](https://github.com/radiolab81/AMWaveSynth/blob/main/www/sferics_sim.jpg "Logo Title Text 1")

### Noise floor (broadband band noise)

Without it the band between the stations is digitally silent. The modulator can add Gaussian noise over the entire generated band, specified as the carrier-to-noise ratio of an unmodulated carrier (external gain 1.0) in a 9 kHz reference bandwidth. The noise level stays fixed, so a carrier faded by an external tool (e.g. the AMWaveSynthPropagationSimulator) loses SNR as it would on a real radio; at 8 bit the noise also acts as dither.

* Start value: `./am_modulator -n 30 ...` (white) or `./am_modulator -n 30 -T ...` (with spectral tilt).
* Runtime control: UDP port 8890, format `<snr_db>[:<bw_khz>[:<tilt>]]`, or `off`. `tilt` 0 = white, 1 = tilted; without the third field the noise stays white. An SNR of 100 dB or more switches the noise off.
* Spectral tilt (`-T` / `tilt=1`): man-made noise falls with frequency (ITU-R P.372: Fam = c - 27.7 log10 f). The tilt approximates this with two one-pole low-pass filters (150 kHz / 400 kHz); the SNR then applies at 1 MHz, with about 19 dB more noise at 200 kHz and about 6 dB less at 1.6 MHz. Measured deviation from the ideal line: 1 dB or less between 200 kHz and 2 MHz (5 MSPS). Below 150 kHz the spectrum stays flat.
* `noise_generator.py` sends location x time-of-day profiles (city ... quiet rural, day ... night/thunderstorm season) and a slowly drifting level, e.g. `python3 noise_generator.py -e 2 -z 3` (`--table` prints the SNR table, `--tilt 0` white noise, `--off` switches the noise off, `--atm-offset -6` lowers the atmospheric part if sferics_generator.py runs in parallel). The man-made levels come from ITU-R P.372; the atmospheric levels and the 110 dB reference carrier are design assumptions, see the header of the script.

Notes: the tilt moves noise power to low frequencies and raises the total power by roughly 6-14 dB compared to white noise. With a single station and an SNR below about 35 dB the DAC may clip (watch the DAC output display); with several stations the headroom is not critical. For wirecast services (Biennophone, TD-HF, Filodiffusione) there is no atmospheric noise, so keep the noise off or very low there.

#### You can also use add-ons like the AMWaveSynthPropagationSimulator https://github.com/radiolab81/AMWaveSynthPropagationSimulator to externally modify the carriers of the AMWaveSynth, for example to simulate day and night propagation or grayline transitions on a real radio.

![UI5](https://github.com/radiolab81/AMWaveSynthPropagationSimulator/raw/main/www/mw_dusk_01.jpg "Logo Title Text 1")

## Prerequisite for compiling on Debian 12/13

build-essential 

cmake

git

libusb-1*-dev 

bc          (for amtxgui)

python3-tk  (for amtxgui)

socat (for remote sdrs)

osmo-fl2k (already in the lib directory and can be built with the associated script)

Please make all shell scripts executable in project dir, amtxgui and lib using `chmod +x *.sh`, if this is not already the case on your system.
Should you require root privileges to run programs like fl2k_, create the necessary exception rule or start the application with root privileges by yourself.

```console
#!/bin/bash
sudo apt update
sudo apt install build-essential cmake git libusb-1.* bc python3-tk xterm ffmpeg socat
git clone https://github.com/radiolab81/AMWaveSynth
cd AMWaveSynth/libs
chmod +x *.sh
sudo ./build_osmo_fl2k.sh
sudo ldconfig
cd ..
chmod +x *.sh
./build_modulators_int.sh
cd amtxgui
chmod +x *.sh
```

