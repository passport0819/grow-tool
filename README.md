# calmag (Grow Tool)

A small Omarchy app with grow-room helpers, one per tab. The launcher calls it
"Grow Tool"; the command stays `calmag`.

The tabs stand in the order of use: Tent (what is now, and what needs a look),
Plan, Water, VPD, Light, and Setup for all that is set once. The pages use the
width of the window: one, two or three columns. Explanations and sources are
folded away under a line that opens them.

## Water

Works out how to mix tap water, reverse-osmosis water and Epsom salt (or
brewing gypsum) for a target EC and a target Ca:Mg ratio by weight. Meant for
watering living soil: no fertiliser, no pH adjustment.

Two sliders set the target EC (100–800 µS/cm) and the Ca:Mg ratio (1–12 : 1).
The recipe shows litres of tap and RO water, grams of Epsom salt (or millilitres
of a stock solution) and, when more calcium is needed than the tap water
brings, grams of gypsum. Below it are the resulting calcium, magnesium and an
estimated EC.

"Round amounts" (key `R`) looks for a recipe that is easy to measure: whole
litres and grams if possible, then halves, then tenths. The amount may change by
up to 20 %, EC and Ca:Mg by up to 2 % each, and those two come first; the recipe says what changed.
The sliders then rest on what comes out, with a mark on the value you set.

The amount goes up to 25 l; rounding never exceeds it. The tap water values are an
example: enter those of your own water report.

The guide bands on the sliders are thin evidence: an EC of 200–400 µS/cm is
one manufacturer's guide for hydro water, and a Ca:Mg of 2–3.5 : 1 comes from
hydro nutrient solutions. Neither is proven for living soil; the app lists its
sources. The EC of gypsum (about 1150 µS/cm per g/l) is an estimate, so measure
the finished mix.

Calcium and magnesium of the tap water can be entered in mmol/l or mg/l.

Resetting the water values to the defaults can be undone until one of them is
changed.

## VPD

The leaf vapour pressure deficit from air temperature, humidity and the leaf's
difference to the air, rebuilt from the Pulse Grow "VPD Chart Maker and
Calculator" spreadsheet: the same formula as its chart tab and the same bands
per growth stage (cuttings, vegetative, flowering). A scale shows on which side
of the ideal band the value is, how far, and by how much the humidity would have
to change; where more of it would bring mould it says cooler instead. It shows the humidity range
that is ideal at the current temperature and a chart of 10–45 °C against
0–100 % humidity, shaded by zone; a click on the chart takes its values. On the
phone a finger on the chart reads them wherever it goes, and a tap takes them.
While the page follows the controller, neither takes anything. A line in the
chart shows where the tent was in the last 24 hours, solid with the lamps on and
dotted with them off. The bands are the manufacturer's guide values.

It also shows the dew point and how far the leaves are above it, and warns of
grey mould (Botrytis): from 80 % humidity at 10–29 °C (University of Kentucky
fact sheet PPFS-GEN-19), and in flowering above 50 % (Oregon State and Utah
State extension). With an AC Infinity controller connected, the page can
follow the controller's air values.

The leaf's difference to the air can be entered for the lamps on and for the
lamps off, as leaves in the dark usually lie closer to the air; while the second
is not entered the first counts for both. The tent, the history, the days and the
tables take the one for the lamps at that time. Day lines written before stay
as they are.

## Light

Worked out for an example setup: two SANlight EVO 3-60 on ports 1 and 2 of the
AC Infinity controller, 45 cm above the canopy in a 120 × 60 cm tent. You pick
the lamp level (0–10) instead of a PPFD: the lamp maker's support names an
average of 1120 µmol/m²/s at full power for this setup (not published),
proportionally less when dimmed. That level N gives N × 10 % of full power is
an assumption (AC Infinity publishes no voltage per level); each level can be
replaced with a measured share.

The page shows the planned daily light integral (DLI, mol/m²/d), the DLI
actually reached yesterday and today so far (summed from the lamp levels in the
history, readings more than 15 minutes apart not bridged), and the light levels
per growth stage (seedling, cuttings, vegetative, flowering) from the lamp
maker's support table, from what the lamp maker publishes, and from two
cannabis trials (Rodriguez-Morrison et al. 2021, Llewellyn et al. 2022) and
Fluence. The Tent page warns while a lamp is on and the light is outside the
support's range for the chosen stage (in flowering 550–1000 µmol/m²/s).

## Tent

One growth stage (seedling, cuttings, vegetative, flowering) counts for VPD,
light and all warnings; changing it on one page changes it everywhere. For VPD
a seedling counts as a cutting. The stage, the days on which the grow and
flowering began, the strains, the limits for notices, the recording and the
connections are entered on the Setup page.

Live readings from the grow room:

- **AC Infinity controller** (written for the UIS Controller 69 Pro+): air
  temperature, humidity, leaf VPD, and the devices on its ports with their
  current speed. A click on a port opens its controls: Off, On (with its speed)
  or Auto, and its automations.
  This goes through the AC Infinity cloud with the requests the phone app
  uses, as documented by the open-source Home Assistant integration
  [dalinicus/homeassistant-acinfinity](https://github.com/dalinicus/homeassistant-acinfinity).
  AC Infinity has no public API, so a change on their side can break it. The
  e-mail, password and access token are kept in the desktop keyring (Secret
  Service, e.g. gnome-keyring), never in a file.
- **Ecowitt soil moisture sensors** (WH51) through the Ecowitt gateway on the
  home network (`/get_livedata_info`, as in
  [alexlenk/ecowitt_local](https://github.com/alexlenk/ecowitt_local)). Nothing
  goes to the Ecowitt cloud. The saved address is asked over plain HTTP in
  whatever network the computer or the phone is. The app can search the local /24 network for the
  gateway.
- **Flowering and harvest** (entered on the Setup page): for each strain, from the day flowering began and
  the breeder's shortest and longest length, typed in days or weeks, the page
  works out the harvest window and ten days more, as breeders often give too
  short a time. The Plan page draws both as bars.
  When the lamps went from long days to 12 hours, it offers that day as the start.
- **History**: a sample every five minutes, 30 days kept in
  `~/.local/share/calmag/history.jsonl`. Before a day's samples go, the day
  leaves one line behind in `days.jsonl` next to it, which is kept for good:
  low, mean and high of every value, separately for lamps on and off, the hours
  at each lamp level, and the share of time in the target range. "Whole grow"
  shows those days. Days missing since the start of the grow are asked for once
  from the AC Infinity cloud. Recorded while the window is open, or
  all the time by the user service `calmag-recorder.service`
  (`calmag --record`), switched on from the Setup page. Times without air readings
  are filled in from the AC Infinity cloud. Samples dated ahead of the clock (it
  was wrong for a while) go to `history-clock.jsonl` next to it.

- **Plan** (page 2, "Curves and times"): light level, hours of light and the exhaust fan's limits
  over the whole grow, as curves whose points are dragged. The change to 12 hours
  has a window and a button; flowering counts from the day it is pressed. Days
  for defoliating and top-dressing lie on the same axis, with a desktop notice
  two days ahead and on the day. Suggested values name their source or say that
  they are assumed. The plan is kept in `~/.config/calmag/plan.json`.
- **Timeline** (page 2, "Overview"): the grow as curves on real dates, a day, a week, a
  month, the whole grow or a year at a time. Temperature, humidity, VPD and light
  lie one below the other, as measured up to now, with the plan's values dashed
  and, for the days to come, alone. A curve's name makes it large. Above them are
  the stage, the work on the plants, the changes, the window for 12 hours and the
  harvest. A click on a day opens a card beside it. Days older than the 30 days of
  readings show their low, mean and high. The work can be dragged to other days;
  light and fan only change on the plan's curves.
- **Photos of the plants** (page 2, Linux only): fetched by themselves from the
  phone's camera folder while the window is open, from the first day of the grow
  on, with the `phone-companion` command (adb; no cloud), a tool of its own that is
  not published; without it this part does not show. A picture model on this
  computer sorts them: photos of the plants go to their day on the timeline,
  unclear ones wait in a strip for a yes or no. Of the others no picture is kept,
  only the number, size and day in the phone and a fingerprint, so that they are
  not fetched again (they can be asked about anyway). One photo large with the values of its time, two days
  side by side, or all days as a film. The copies are smaller, without place and
  camera data, in `~/.local/share/calmag/photos`, readable by the user only.
  The model comes with `bin/get-plant-model` (90 MB, once; SigLIP 2, Apache
  licence); without it every photo is asked about.
- **The plan sets the controller**, once that is switched on in the page (tried
  with a Controller 69 Pro only). It keeps two automation groups of its own,
  "Grow Tool light" (ports 1 and 2) and "Grow Tool climate" (port 3), takes
  every group whose name begins with "Grow Tool " for its own, and
  changes them on the day a value of the plan changes, with a notice. **The ports
  are fixed:** switch this on only when your lamps are on ports 1 and 2 and the
  exhaust fan is on port 3. Anything else there, a heater say, would be switched
  like a lamp or a fan. The
  user's groups for these ports are switched off meanwhile, and one button
  brings them back; their rules for other ports are taken along. Before each
  change all automations are backed up to
  `~/.local/share/calmag/controller-backup/`, and every single write is read
  back. When something fails on the way, or the controller does not run the new
  groups within two minutes, it goes back by itself, as soon as there is a
  connection. The controller knows no
  dates, so this computer has to be on at some time after a change is due; until
  then the last values go on. State: `~/.config/calmag/drive.json`.
- **Notices**: a desktop notice when the tent stays too warm (30 °C), too cold
  (15 °C) or too humid (80 %) for about a quarter of an hour, and when the
  controller is offline or sends no readings for about half an hour; again
  after a day while it lasts. The limits can be changed. Each soil sensor can
  have its own limit below which the app reminds you to water. A soil sensor
  whose battery the gateway calls low is named once a week. Notices need the
  window open or the recorder service running.
- **Tables**: "Save as tables (CSV)" on the Setup page writes the samples and the days to the
  downloads folder and never replaces a file there.

The window follows the Omarchy theme, font and language (English and German).
Settings are saved to `~/.config/calmag/settings.json` (water),
`~/.config/calmag/vpd.json` (VPD, start of the grow),
`~/.config/calmag/light.json` (light), `~/.config/calmag/alerts.json` (notices)
and `~/.config/calmag/sensors.json` (the Ecowitt gateway's address). Two open
windows take over each other's changes.

## Keys

| Key | Action |
|---|---|
| 1 – 6, Ctrl+Tab | Tent, Plan, Water, VPD, Light or Setup |
| ↑ ↓ | Water: target EC ±10 (Shift ±50) · VPD: air temperature ±0.5 °C (Shift ±2) |
| ← → | Water: Ca:Mg ±0.1 (Shift ±1) · VPD: humidity ±1 % (Shift ±5) |
| + − | Water: amount ±0.5 l |
| W | Water: show or hide your water and salts |
| C | Water: copy the recipe |
| R | Water: round the amounts |
| S | VPD and Light: next growth stage |
| ↑ ↓ ← → | Light: lamp level ±1, light hours ±0.5 h |
| Ctrl+Z | Plan: take back the last change of a curve |
| Arrows, Page Up/Down, Del | Plan: move, choose or remove a point |
| ← →, Page Up/Down, Home, Enter, Esc, Shift+arrows | Timeline: choose a day, turn the page, go to today, open the day, close its card, move its work |
| ← →, Space, Esc | Photos: earlier or later, play or pause the film, close |
| R | Tent: fetch the readings now |
| ? | Show or hide the shortcuts |
| Q, Esc | Quit |

## Build

```sh
bin/build      # build/calmag
bin/test       # Qt Test, offscreen
bin/install    # makepkg -fsi, adds it to the app launcher
bin/look pics  # pictures of every page with made-up readings, without a screen
```

Built with CMake and Qt 6.12.

### Android phone

An app of its own for a phone (`org.omarchy.growtool`, Android 9 or later,
arm64), from the same code as the desktop's pages: the air, the lamps, the
devices and the pots now, the history, the leaf VPD and the watering mixer. It
only reads: whatever would change the
controller is refused before it is sent, so it cannot get in the way of the
computer that carries out the plan. While it is not on screen nothing of it
runs but the short look for the notices; what it missed it gets from the AC
Infinity cloud when it is opened.
Soil moisture comes from the gateway in the home network only, and its history
only grows while the app is open there. No photos, no plan.

It has notices of its own, each with a switch: too warm, too cold, too humid,
controller unreachable, time to water (at home only). A pot with a limit also
tells of a low sensor battery, after two looks at home. About every quarter of an
hour Android starts it for a few seconds without a window, with no lasting
symbol in the status bar. If something is off then, the look asks the cloud for
the minutes before, so that one look is enough to tell what lasts from a door
left open. Android asks once whether the app may show notices. To save power it
may put the looks off for hours while the phone lies still; the Setup page can
ask Android not to, and says when the last look was and how long the longest
pause.

```sh
bin/build-phone --open       # needs ~/Android: NDK r30, platform 37, Qt 6.12.1 for
                             # android_arm64_v8a, OpenSSL 3 from KDAB/android_openssl
bin/build-phone
PHONE=<serial> bin/deploy-phone --settings   # the first time; copies the stage, days,
                                             # strains, leaf offset, lamp levels, limits, the
                                             # gateway's address, water and salts, and the history
bin/deploy-phone --water     # copies the watering page's values only (needs both builds)
bin/deploy-phone             # later versions; open the app afterwards,
                             # until then there are no notices
CALMAG_LOOK_PHONE=1 bin/look pics 412 830    # pictures of its pages
```

The sign-in to AC Infinity is typed on the phone and kept there, encrypted with
a key from the Android Keystore. With `--settings` or `--water` a build whose files adb can
reach is on the phone for a moment; the closed one replaces it.

The app is signed with the debug key that the Android tools made on your
computer. Whoever has that file and may use adb on your phone can replace the
app and read what it keeps, so do not give the file away, and do not hand out
an APK signed with it.

## Values and checks

Temperature targets per stage (lights on / off): cuttings 24–28 / 17–25 °C,
vegetative 22–28 / 17–25 °C, flowering 22–26 / 17–22 °C, after the rooms in which
studies grew cannabis (listed in `src/climate.h`; for the VPD in `src/vpd.h`);
below 15 °C or above 30 °C counts as far off.

The water math matches the web calculator the app replaces; `bin/test` checks
six reference cases computed from that calculator and eight VPD values copied
from the spreadsheet's chart. The AC Infinity and Ecowitt parts are tested
against a small local HTTP server that answers like the real services, and one
test loads the whole window offscreen.

## Licence

MIT, see `LICENSE`. What comes from others stands in `NOTICE.md`.
