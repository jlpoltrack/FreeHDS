# OpenOSC Panel

**Your ZOYI ZT703S on OpenOSC firmware, driven from the browser.** Oscilloscope, signal
generator, Bode plotter and multimeter on a big screen, over USB or Wi-Fi. No drivers, no
install, no backend. Your data never leaves your machine.

[![Build](https://img.shields.io/github/actions/workflow/status/Fyfar/openosc-panel/ci.yml?branch=main&label=build)](https://github.com/Fyfar/openosc-panel/actions/workflows/ci.yml)
[![Version](https://img.shields.io/github/package-json/v/Fyfar/openosc-panel?label=version&color=3b82f6)](https://github.com/Fyfar/openosc-panel/blob/main/package.json)
[![License: MIT](https://img.shields.io/badge/license-MIT-22c55e)](./LICENSE)
![Firmware: OpenOSC 0.21.4+ only](https://img.shields.io/badge/firmware-OpenOSC%200.21.4%2B%20only-f59e0b)
![Stack: Vite · React · TypeScript · Tailwind](https://img.shields.io/badge/stack-Vite%20·%20React%2019%20·%20TypeScript%20·%20Tailwind%20v4-3b82f6)

![OpenOSC Panel: oscilloscope, generator, Bode and multimeter for the ZOYI ZT703S on OpenOSC firmware, shown as the multimeter, oscilloscope and generator views](./images/hero.jpg)

### **[Open the app →](https://fyfar.github.io/openosc-panel/)** · [User guide →](https://github.com/Fyfar/openosc-panel/wiki)

> [!IMPORTANT]
> This panel works **only with the [OpenOSC](https://github.com/bve/OpenOSC) firmware**. The
> stock ZOYI firmware has no remote control over USB. Still on stock firmware? See
> [below](#stock-firmware).

## How to run it

**Over USB** use **Chrome, Edge, Opera or Firefox 151+** on a desktop (not Safari). Plug the
device in, then pick one:

1. **Open the [live app](https://fyfar.github.io/openosc-panel/).** Nothing to install. Optional:
   install it from the address bar and it gets its own window and icon, works offline, and
   offers updates when you're online.
2. **Download one file:**
   [`openosc-panel.html`](https://github.com/Fyfar/openosc-panel/releases/latest/download/openosc-panel.html)
   from the latest release and open it in Chrome or Edge. It needs no internet and no server,
   and works from a USB stick too. It doesn't update itself: download it again for a newer
   version.

Then click **Connect device** and choose the meter's serial port.

**Over Wi-Fi** any browser works, Safari and every browser on iPhone and iPad included. You need
the ZT703S / ZT706S Wireless Module with **Wi-Fi SCPI** on (*Settings → Wireless Module*). Pick
**Wi-Fi** in the panel and it opens the panel your module serves,
[`http://openosc.local/panel/`](http://openosc.local/panel/), which connects over Wi-Fi. One
wireless client at a time; USB takes priority.

**Bluetooth** doesn't work yet: it waits on a fix in the Wireless Module firmware.

> [!NOTE]
> Wireless is slower and less precise than USB because of the protocol's limits. Expect roughly
> 70% of USB's speed, sometimes less, and coarser scope traces, FFT and Bode points. USB still
> gives the full speed and accuracy the hardware has.

## Features

### Multimeter

- **Up to a week of continuous logging**, 1.8 million readings, with the whole run on the chart
  and every spike and overload still visible.
- **Your measurements are safe.** After a page reload, a tab or browser crash or a power cut, the
  panel offers to restore the recording and you carry on logging.
- **Start and stop logging on the reading itself**: log only while a current is above or a
  voltage below a value you set, once or every time it happens. No need to watch the meter.
- Trend chart, histogram and statistics describe exactly the readings you logged; one click
  exports them as CSV.
- **Battery capacity and drain tests**: a DC current log counts the charge in mAh / Ah, by the
  same rule as the meter's own counter.
- **Thermocouple types B, E, J, N, R, S and T**, besides the meter's own type K: the panel converts
  the meter's millivolts (NIST ITS-90) with a cold-junction temperature you enter.
- **Safety reminders**: a red warning above 60 V DC or 30 V AC, and a reminder to move the red lead
  when you leave the current ranges.

### Oscilloscope

- The device's own measurements (frequency, Vpp, RMS, duty and more) and the hardware frequency
  counter on each channel.
- **An FFT you can measure on:** peak frequency and level, two markers for differences, and plain
  notes on the panel when a spectrum can't be trusted.
- **Catch glitches and bad pulses** with Pulse width, Runt and Rise/fall triggers: set the
  polarity, the levels and a time limit like `50us` (OpenOSC 0.21.19 or newer).
- **Decoded serial data in a table:** turn on the meter's decoder (Analyze → Decoder: UART, RS-232,
  RS-485, DMX512, I2C, SPI, LIN or CAN), then **Decode** in the panel lists every decoded event with its time,
  hex, ASCII and error flags. Off by default; while off the panel doesn't ask the meter for anything extra.
- Export the full capture record as CSV, not just what's on screen.
- **XY mode:** plot CH2 against CH1 for Lissajous figures, component curves or vector art. Anything with
  two analog outputs can draw on it, like a clock face from an ESP32 driving its two DACs into CH1 and CH2.
  Dots or lines; needs both channels on and OpenOSC 0.21.9 or newer.
- **Keyboard shortcuts**, so your hands can stay on the probes: Space Run/Stop, S Single, ←/→ time/div,
  ↑/↓ volts/div, 1/2 pick the channel the arrows change. The keyboard icon on the scope lists them.

### Bode plot

- **One click sweeps the generator** and re-ranges each channel as the gain changes, so small signals
  in a filter's stopband are still measured properly.
- **The same results as the device's own Bode:** peak or notch, both −3 dB corners and the
  bandwidth, gain and phase margin, and the roll-off in dB per decade.
- **A and B cursors** that snap to measured points and read frequency, gain and phase at each, plus
  the difference between them. Hover for any point, drag to zoom, export every point as CSV.
- Sets the scope up for the sweep itself, whatever you left it at, and puts your scope and
  generator settings back when it's done, trigger included.

### Generator

- Type frequencies the way you say them: `10k`, `2.5 MHz`, `500 mHz`.
- Keeps running while you work in another view.

### Everywhere

- **Control the device from your computer.** The settings you'd otherwise dig for with the small
  screen and buttons (timebase, volts per division, trigger, meter function and range, generator
  shape and level) are a click away on a big screen, and changes made on the device's own
  buttons show up in the panel too.
- Lock the device's buttons while you work from the computer, and save a picture of the device's
  own screen.
- The panel switches the device between its scope and multimeter modes for you, in about a
  second. Switched with the MODE key on the device instead? The panel reconnects by itself and
  opens the matching view. After you click Disconnect it stays disconnected.
- **Your saved files, on your computer:** list the device's screenshots, logs, captures, decoder
  and FRA files and download them, compressed captures unpacked (OpenOSC 0.21.9 or newer).
  Read-only by design: nothing is deleted or overwritten.
- For advanced users: a console to send the firmware's text commands (SCPI) directly.
- **Your firmware stays untouched.** The panel never uploads firmware or restarts the device into
  Recovery, and refuses those commands in any spelling, from the console or from a script or AI
  agent driving the panel, so nobody can brick a device by accident.
- **Four colour themes** for the whole app, charts included: Dark and Carbon, Datasheet and
  Front Panel. By default the panel follows your system's dark/light setting (Dark or Datasheet)
  and switches when the system does; pick a theme with the palette button to override it.
- Install it as an app from the browser's address bar: no installer, and it works offline once
  you've opened it online.

## What you need

- A **ZOYI ZT703S** with **OpenOSC 0.21.4 or newer** (tested on 0.21.4 to 0.21.19). Older or
  unrecognised firmware gets a warning before connecting, and features it lacks stay off. The
  **ZT706S** should work too, but nobody has tried it on real hardware yet. Reports welcome.
- **OpenOSC 0.21.9 or newer is recommended:** the scope updates about three times faster,
  short glitches stay visible on long captures, and the measurements come from the device
  itself. Older firmware still works, with measurements computed in the browser.
- On the device: USB on in *Settings → Files & USB*, and performance profile 200/100 (faster
  profiles switch USB off).
- **USB:** Chrome, Edge, Opera or Firefox 151+ on desktop. Safari and iOS have no Web Serial.
- **Wi-Fi:** the Wireless Module and **OpenOSC 0.22.19 or newer** on both the meter and the
  module. Any browser, phones and tablets included.

> [!CAUTION]
> **The USB port is not isolated.** Probe ground is tied to your computer's ground. Never
> measure mains while the cable is in.

## Stock firmware?

The stock firmware has no remote control, so the panel can't connect to it. Two options:

- **Keep it and use [Multimeter·Live](https://github.com/Fyfar/multimeter-live)**
  ([open the app](https://fyfar.github.io/multimeter-live/)). It reads the multimeter through
  the meter's serial output over a USB-UART adapter or Bluetooth. Multimeter only: no scope,
  generator or control.
- **Install OpenOSC.** The [OpenOSC README](https://github.com/bve/OpenOSC#installation) and
  [wiki](https://github.com/bve/OpenOSC/wiki/Installation) cover installing it and going back
  to stock. Flashing firmware is at your own risk.

## Good to know

- Scope and multimeter can't run at the same time: they are separate USB profiles on the
  device. The generator keeps running across the switch.
- The multimeter recording is kept until you press **Clear data**. At 1.8 million readings
  logging stops: export the CSV, then clear to start a new one.
- The panel remembers its own view settings between visits: colour theme, scope cursors and open
  sidebar sections, FFT window/scale/span, the Bode range and points, and the multimeter chart's time
  window and manual Y range. The device's settings stay on the device. The multimeter recording is
  saved too; scope captures and Bode results start fresh.
- Each online launch loads the latest version. If a new one comes out while the panel is open,
  it asks first (**Update** / **Later**) and never reloads on its own, so an unsaved log is safe.
- One device, one tab: the serial port is exclusive.

Every view, its limits, what to expect from its speed and how to fix common problems are in the
[user guide](https://github.com/Fyfar/openosc-panel/wiki).

> Independent project, not affiliated with ZOYI or ZOTEK, and separate from the OpenOSC
> firmware project. Product names are used only to identify the hardware.

## Development

Needs Node 22.18+.

```sh
git clone https://github.com/Fyfar/openosc-panel.git && cd openosc-panel
npm install
npm run dev
```

Then open [http://localhost:5173](http://localhost:5173).

To host your own copy, run `npm run build` and serve `dist/` from any static host with HTTPS.
On GitHub: fork the repo, set *Settings → Pages → Source* to **GitHub Actions**, then run
*Actions → Deploy to GitHub Pages → Run workflow*.

## Contributing

Issues and pull requests are welcome, ZT706S reports most of all. Before sending code, run
`npm run build`, `npm run check` and `npx fallow`.

## Support

OpenOSC Panel is free and will stay free. I build it in my spare time, on my own meter. If it
saved you some time at the bench, or you just want to say thanks, you can chip in. It's entirely
optional and unlocks nothing.

Ko-fi doesn't work in my country, so these are the options that do:

| Method | How |
|---|---|
| PayPal | Send to `github@fyfar.uk` |
| Card, Apple Pay, Google Pay | [Monobank jar](https://send.monobank.ua/jar/3AkjJ2Sdzm). Any Visa or Mastercard from any bank works. The jar is in Ukrainian hryvnia and your bank converts it: 200 UAH is about $5, 400 UAH about $10, 600 UAH about $15 |
| USDT | `TJRxeLnhz9HVtbNYGnABvd7nodz2A7381f` on the TRON network (TRC-20 only; other networks will lose the funds) |

If none of these work for you, that's fine. Money isn't the only way to help:

- Tell me what broke. A bug report with your meter model and firmware version is worth more than a coffee.
- Try it on a ZT706S or on firmware I haven't tested. My bench only has a ZT703S.
- Tell other owners of these meters that it exists.
- Send a small pull request: a typo, a doc fix, anything.

Thanks for using it either way.

## License

[MIT](./LICENSE)
