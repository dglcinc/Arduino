<!-- SPDX-License-Identifier: CC-BY-NC-4.0 -->
<!-- Copyright David Lewis -->

# AirMaster: build, label and flash

An AirMaster works with no pivac. It serves its own web page, and its owner connects with a phone, tablet or computer. Each unit has its own setup password, printed on its label.

## Make a page of labels

```bash
python3 -m venv ~/.config/airmaster/venv
~/.config/airmaster/venv/bin/pip install -r AirMaster/factory/requirements.txt
~/.config/airmaster/venv/bin/python AirMaster/factory/airmaster_factory.py sheet --print
```

`sheet` makes 12 new identities, records them in the ledger and prints a Letter page of 12 labels, in serial order. Print at 100 % and check the 50 mm bar. The PDF is kept in `~/.config/airmaster/labels`.

The label is the Rev D one, a 56.8 × 54.4 mm rectangle for the pocket in the printed case's face. `--rev c` on `sheet` or `labels` prints the notched 57 × 60 mm label for a Rev C board in its Hammond box. A unit moved from a Rev C box to a Rev D case keeps its identity: `labels AM-0003` prints its label again in the Rev D shape.

## Flash boards

```bash
arduino-cli compile -b rp2040:rp2040:rpipicow:usbstack=tinyusb_host,flash=2097152_1048576 --output-dir build AirMaster
~/.config/airmaster/venv/bin/python AirMaster/factory/airmaster_factory.py flash --uf2 build/AirMaster.ino.uf2 --count 5
```

Build against Adafruit TinyUSB Library 3.7.4 (`arduino-cli lib install "Adafruit TinyUSB Library@3.7.4"`). A build with 3.7.7 mounts the Unico USB board and reads bytes from it, but no SCB frame ever parses.

1. Unplug 24 VAC and the USB-A cable. The micro-USB port and the converter share pin 40, so a computer must never meet 24 VAC.
2. Hold BOOTSEL, plug USB into the micro-USB port and let go.
3. The tool loads the firmware with the next unused identity, reads it back and names the label, such as `Use label AM-0005`.
4. Stick that label on that box.

| Case | What happens |
|---|---|
| Flash fails | The label stays unused for the next board |
| Board already has an identity | It keeps it, and the tool names its existing label |
| No unused labels | The tool stops and asks for a new sheet |
| Label damaged | `labels AM-0005` prints it again |

`list` shows every unit without its password. A setup password is eight lowercase letters and digits, without 0, 1, i, l or o. `retire` voids every unused label in the ledger, so the next flash takes one from a newer sheet; destroy the voided labels. `retire --all` voids flashed units too; re-flash each with `flash --new-identity`, which keeps the unit's saved settings, and stick on the label it names. `flash --serial AM-0014` gives a replacement board that unit's identity, so the serial and label move to it; then re-flash or retire the old board, since two boards must never share an identity.

The ledger, `~/.config/airmaster/units.csv`, and the PDFs hold every password. They stay outside this repo and readable only by you. Back up the ledger.

## First setup, as the owner sees it

1. Power the unit with the USB cable to the Unico plugged in.
2. Scan the label's QR code, or join `AirMaster-XXXX` with the label's password. A setup page opens, or browse to `http://192.168.42.1`.
3. Choose the home WiFi and name the unit. The password on the label is also the password for changing settings; the Unit tab changes it.
4. The unit restarts onto the home WiFi. Open `http://<name>.local`.

If the join fails, the setup network returns within about a minute and its page gives the reason. If the unit cannot join its saved WiFi, at power-up or after losing it, the setup network comes up until someone uses it. With nobody on it the unit tries the saved WiFi again after 1 minute, then 1, 2 and 5 minutes, then every 10. `/api/info` keeps the first failure of each run as `join_fail`: the radio's status, whether the scan saw the network and at what signal, and why the unit had booted. For a forgotten password, power it off and on three times, within 30 seconds each, join the setup network and save: the password goes back to the one on the label.

The admin password is shared. A unit that has one offers it to the other AirMasters it hears: within seconds of a change on its page, and every 5 minutes after. A unit with no admin password takes the first one offered. A unit that has one takes a change only from a unit that held the same password before, so a unit with an unrelated password is left alone. The label's password still opens a unit that has taken none. A password typed on a unit's page that other units already hold joins their group: the largest one it fits, or the one with the lowest id among equals. The unit checks a moment after the change, and the page logs in again by itself. Three limits remain:

- A unit off the network through two changes keeps the password it had. Log in to it with that password and set the new one there.
- A password set on several units in the same second can leave them in separate groups, each holding the same password. Set it once more on each unit, one at a time, and they settle on one group.
- After the forgotten-password recovery a unit takes no password from the others until one is set on its own page, or the others would hand the forgotten one back. Recover each unit and set the new password on each.

The units exchange the password's salt and hash over the home network without TLS, as a browser sends the password itself at login. Any device on that network can give a password to a unit that has none; recovery undoes it. A unit answers any device with its password's salt and a short id of the hash, which is enough to test guesses offline, so the admin password keeps units apart and guards nothing more.


With more than one AirMaster on the network, each one's page shows a tile for every unit under its name, with the unit's type, the call in force and the blower's airflow and speed, and a tap on a tile opens that unit. The tiles run across the top of a wide screen and stack on a phone. Each page reads the other units' `/data` lines for them, which every unit allows from another origin. Also,

**Behind a reverse proxy.** The page asks only for relative addresses, so a proxy can serve each unit under a path named for its host, such as `/airmaster/master-bedroom/` and `/airmaster/great-room/`, with the trailing slash. Served that way the tiles link to the sibling paths, so the units must share one parent path and each path must end in the unit's host name. The proxy should send the unit only its own `s` cookie, rewrite that cookie's path to the unit's path, keep every request line under 400 characters, and put its own login in front, because the Settings tab changes the air handler. An nginx example is in pivac's `CLAUDE.md` under Remote Access.

`http://airmaster.local/` always reaches one of them: the unit with the earliest serial takes that name, and if it goes off the network the next one takes it within a few minutes. Each unit also keeps its own name, such as `http://master-bedroom.local/`, while it does not hold `airmaster.local`.
## Extra 1-wire probes

The 1-wire connector takes up to eight DS18B20s in parallel on V, D and G. Two are the coil's water supply and return, chosen by ROM on the Unit tab under Sensors. The owner can name up to six more there: a ceiling probe, a refrigerant line. A name is 1 to 8 of a-z, 0-9 and `_`, starting with a letter, and each named probe has its own offset in °F.

A named probe reads on the Status tab under Other temperatures, on the unit's data line as `t_<name>` (`"t_ceil":78.40`), and in Home Assistant as a temperature sensor. It is left off the line when it does not read, like the other four. Clearing the name stops the reading and removes the Home Assistant entity.

Find probes searches the bus for a probe plugged in since power-up. The page then states how many probes are on the connector and how many are new. The unit also searches every 30 s while a water probe or a named probe is missing, and the others keep their readings through the search.

Choose and save the water pair before naming an extra probe. A unit with no pair saved takes the first two probes in ROM order as supply and return, which holds only while there are two. With three or more and no pair saved, the water temperatures read nothing and the Unit tab says so.

One probe that leaks to its pipe or shorts the data line takes every probe on the connector down, the water pair included. Splice extras so that one can be lifted off alone.

## The API

Every change the page makes is one of the calls below, so a script on the network can do all of it. Two things need a person at the unit: first setup, because a new unit has no WiFi to be reached on, and the three power cycles that reset a forgotten password.

Reading needs no login. A change needs the `X-AirMaster: 1` header and the login cookie, which `POST /api/login` returns and which lasts 30 days. Bodies are form-encoded and answers are JSON; an error carries `error` and an HTTP status of 400 or above.

```
curl -c jar -H 'X-AirMaster: 1' --data-urlencode password@pwfile http://kitchen.local/api/login
curl -b jar -H 'X-AirMaster: 1' -d led=40 http://kitchen.local/api/unit
curl -b jar -H 'X-AirMaster: 1' --data-binary @AirMaster.ino.bin http://kitchen.local/api/update
```

| Call | Login | Does |
|---|---|---|
| `GET /data` | no | The data line |
| `GET /settings` | no | Stored SCB settings, job state |
| `GET /api/info` | no | Unit, WiFi, probes, offsets |
| `GET /api/units` | no | The other units heard |
| `GET /api/backup` | no | The saved original settings |
| `GET /api/log` | yes | The last 2,000 characters of the log |
| `POST /api/login` | | `password`; sets the cookie |
| `POST /api/logout` | yes | Clears the cookie |
| `POST /api/unit` | yes | Unit settings, note 1 |
| `POST /api/wifi` | yes | Another WiFi, note 2 |
| `POST /api/rescan` | yes | Searches the 1-wire bus |
| `POST /api/settings/read` | yes | Reads the SCB's settings, note 3 |
| `POST /api/set` | yes | Changes SCB settings, note 3 |
| `POST /api/restore` | yes | Writes the original settings back |
| `POST /api/update` | yes | Firmware; the body is the `.bin` |
| `POST /api/reboot` | yes | Restarts |
| `POST /api/factory-reset` | yes | Erases WiFi, name, password, backup |
| `POST /api/setup` | | Setup network only |

1. `/api/unit` takes any of these, and changes only the ones sent: `name`; `admin` (a new password, 8 or more characters); `romsup` and `romret` together (the water pair, 16 hex digits each); `extras` (the whole list of named probes as `rom:key:offset;…`, empty to clear); `offwsup`, `offwret`, `offasup`, `offaret` (°F, within 20); `led` (0 to 100); and the MQTT group, which `mqtthost` opens: `mqtthost`, `mqttport`, `mqttuser`, `mqttpass` (blank keeps it), `mqttclearpass`, `mqttwrites` (`1` allows airflow changes). A new name shows in the host name after a restart.
2. `/api/wifi` takes `ssid` and `pass`. The unit restarts and tries the new network. If the join works it saves the network; if not it returns to the saved one and `/api/info` gives the reason as `error`. A unit that moves to another network takes a new address there.
3. The SCB calls start a job and return at once. Poll `GET /settings` until `job` is `idle`, then read `result`. `/api/set` refuses with `read_first` until one read has saved the originals. Its fields are `cfm.<mode>` and `rpm.<mode>` for `G`, `Y1`, `Y2`, `W1`, `W2`, `E`; `air.percent`, `air.blower`, `air.sqft`, `air.occupants`, `air.runmin`, `air.interval`, `air.bedrooms`, `air.eac` (`on`, `off`), `air.mode` (`auto`, `fixed`); `auto.style` (`energysaver`, `maxcomfort`); and `damper` (`poweropen`, `powerclose`).

Behind the reverse proxy the same calls work under the unit's path, with the proxy's own login in front.

## Home Assistant

On the Unit page, under Home Assistant (MQTT), give the broker's address, and a user name and password if it needs them. Each unit then appears in Home Assistant as a device, with its four temperatures, airflow, blower speed, WiFi signal and six thermostat calls. Two diagnostic entities describe the air handler: Unit type reads as on the unit's page, such as "Unico 2430", and Control board reads Connected while the Unico control board is sending. Once the board has sent nothing for 10 seconds, Control board reads Disconnected and Unit type, airflow, blower speed and the calls read unknown.

Changing stored airflow from Home Assistant has its own switch, off by default. With it on, six number entities appear. They obey the same limits as the page and refuse retained commands. They allow one change per 10 minutes and 24 per power-up, since each one writes to the SCB's memory. The reason for each refusal is published on `airmaster/<id>/write_result`.

Home Assistant can also read a unit over HTTP with no broker: an integration finds each unit by its mDNS record and polls `/api/info` and `/data` (The JSON bodies, below). Use one path per unit, since both together create every entity twice.

The MQTT connection has no TLS. Topics are `airmaster/<id>/state`, `/status`, `/write_result` and `/set/cfm/<G|Y1|Y2|W1|W2|E>`, with discovery under `homeassistant/`.

## The JSON bodies

Version 1. A program that reads a unit, such as the Home Assistant integration, depends on the keys below. `api` in `/api/info` and in the mDNS record carries this version. It rises only when a listed key is removed or changes its meaning; a new key leaves it alone, so a reader ignores keys it does not know. Firmware before 1.3.3 sends no `api` and no `fw` in the mDNS record, and its bodies match version 1 from 1.3.0.

**The mDNS record.** Each unit announces `_airmaster._tcp` on port 80 with these TXT keys. The instance name is the unit's host name, or `airmaster` on the unit that holds `airmaster.local`, so identify a unit by `serial`.

| Key | Holds |
|---|---|
| `serial` | The serial, `AM-0006` |
| `name` | The owner's name for the unit |
| `host` | The unit's own host label |
| `fw` | The firmware version, `1.3.4` |
| `api` | The version of these bodies |

**`GET /data`**, also `GET /` to anything that does not ask for HTML. Numbers unless noted. A key is absent when its reading failed, and every SCB key is absent once no status frame has arrived for 10 s.

| Key | Holds |
|---|---|
| `wsup`, `wret` | Coil water supply and return, °F, offsets applied |
| `asup`, `aret` | Supply and return air, °F, offsets applied |
| `t_<key>` | One per extra probe the owner named, °F |
| `g`, `y1`, `y2`, `w1`, `w2`, `e` | SCB: each call, 1 or 0 |
| `cfm`, `rpm` | SCB: airflow in ft³/min and blower speed |
| `cfm_g`, `cfm_y1`, `cfm_y2`, `cfm_w1`, `cfm_w2`, `cfm_e` | SCB: stored airflow per call, ft³/min |
| `flags`, `model`, `scb_age` | SCB: status flags, unit type, seconds since the last frame |
| `y2_s` | Seconds on Y2 since power-up |
| `cal` | 1 when any offset is set on the unit |
| `rssi` | WiFi signal, dBm |
| `uptime_ms`, `reboots` | Milliseconds since this boot; restarts since power-on |
| `last_boot` | Text: why this boot happened |

`model` is the Unico's size as a number, 2430 on a Unico 2430, and is absent until the SCB reports one. `scb_age` is present while the SCB is reporting and absent otherwise, so its presence is the test for a connected control board. The MQTT state message is this same body, and the Unit type and Control board entities read these two keys.

**`GET /api/info`.** The keys a reader may depend on; the page uses others, which can change.

| Key | Holds |
|---|---|
| `api` | The version of these bodies |
| `fw` | The firmware version, text |
| `serial`, `name`, `host` | As in the mDNS record; `serial` is empty on a board with no factory identity |
| `mode` | `normal` on the home WiFi |
| `ip` | The unit's address, text |
| `model` | The SCB's unit type, 0 with no frame |
| `probes` | A list; an entry with `key` is an extra probe named `t_<key>` on the data line, and `gone` marks one no longer on the bus |

## Tests

| Covers | Command |
|---|---|
| Identity, config, passwords, HTTP | `cd AirHandlerPico/test && python3 check_unit.py` |
| MQTT against a real broker, in a Python 3.11 venv with `amqtt paho-mqtt jinja2` | `cd AirHandlerPico/test && python -u check_mqtt.py` |
| Factory flow, simulated board | `python3 AirMaster/factory/test_factory.py build/AirMaster.ino.uf2` |
| The page in headless Chrome, against `web/sim.py` | `python3 AirMaster/web/test_page.py` (needs `playwright`) |

After editing `web/index.html`, run `AirMaster/web/build_page.py`, which writes `AirHandlerPico/web_page.h`. The same header carries the home-screen icons and their web manifest: a phone that adds the page to its home screen shows the DL monogram, from `/apple-touch-icon.png` on iOS and from `/manifest.webmanifest` on Android. `web/gen_icon.py` (Pillow) draws `icon.svg` and the three PNGs; run it only when the icon changes, then run `build_page.py`.
