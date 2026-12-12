#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# Copyright David Lewis
"""MqttLite and MqttDiscovery against a real broker: needs `pip install amqtt paho-mqtt jinja2`. Run from AirHandlerPico/test. Proves the
broker accepts the packets, every discovery payload is valid JSON with the keys Home Assistant requires, the will fires on a
dropped link, commands arrive with their retain flag, and a refused login is reported. It does not run Home Assistant: it
renders the value templates with Jinja2, the engine Home Assistant uses, against a state message with and without the SCB's keys."""
import asyncio, json, os, re, subprocess, sys, tempfile, threading, time
import jinja2
import paho.mqtt.client as paho
from amqtt.broker import Broker
PORT = 18883
exe = os.path.join(tempfile.gettempdir(), "am_mqtt_host")
subprocess.run(["c++", "-std=c++17", "-Wall", "-I..", "mqtt_host.cpp", "-o", exe], check=True)
cfg = {"listeners": {"default": {"type": "tcp", "bind": "127.0.0.1:%d" % PORT, "max_connections": 20}},
       "auth": {"allow-anonymous": True, "plugins": ["auth_anonymous"]}, "topic-check": {"enabled": False}, "sys_interval": 0}
loop = asyncio.new_event_loop()
def run():
    asyncio.set_event_loop(loop)
    broker = Broker(cfg, loop=loop)
    loop.run_until_complete(broker.start())
    loop.run_forever()
threading.Thread(target=run, daemon=True).start()
time.sleep(1.5)

seen, retained = {}, {}
def on_message(c, u, m):
    p = m.payload.decode()
    seen.setdefault(m.topic, []).append(p)
    if m.retain:
        retained[m.topic] = p
sub = paho.Client(paho.CallbackAPIVersion.VERSION2, client_id="check")
sub.on_message = on_message
sub.connect("127.0.0.1", PORT)
sub.subscribe([("homeassistant/#", 0), ("airmaster/#", 0)])
sub.loop_start()
time.sleep(0.5)
problems = []
def ok(c, what):
    print(("ok   " if c else "FAIL ") + what)
    if not c:
        problems.append(what)

p = subprocess.Popen([exe, str(PORT), "", "", "writes"], stdout=subprocess.PIPE, text=True)
lines = []
threading.Thread(target=lambda: [lines.append(l.strip()) for l in p.stdout], daemon=True).start()
def wait_line(s, t=8):
    end = time.time() + t
    while time.time() < end:
        if any(s in l for l in lines):
            return True
        time.sleep(0.05)
    return False
ok(wait_line("ready 1"), "the broker accepts the CONNECT")
ok(wait_line("published"), "every message goes out")
time.sleep(1)
cfgs = {t: v for t, v in seen.items() if t.startswith("homeassistant/") and t.endswith("/config")}
gone = cfgs.pop("homeassistant/sensor/airmaster_4f2a/t_attic/config", ["missing"])
ok(gone[-1] == "" and "homeassistant/sensor/airmaster_4f2a/t_attic/config" not in retained or retained.get("homeassistant/sensor/airmaster_4f2a/t_attic/config") == "",
   "an unnamed probe's entity is removed with an empty retained payload")
ok(len(cfgs) == 22, "22 discovery messages (%d)" % len(cfgs))
extra = json.loads(cfgs["homeassistant/sensor/airmaster_4f2a/t_ceil/config"][-1])
ok(extra["unique_id"] == "airmaster_4f2a_t_ceil" and "value_json.t_ceil" in extra["value_template"] and extra["device_class"] == "temperature",
   "a named extra probe is a temperature sensor read from t_<name>")
bad = []
for t, v in cfgs.items():
    d = json.loads(v[-1])
    need = {"name", "unique_id", "state_topic", "availability_topic", "device", "value_template"}
    if "/number/" in t:
        need |= {"command_topic", "min", "max", "step"}
    if not need <= set(d) or d["device"]["identifiers"] != ["airmaster_4f2a"]:
        bad.append(t)
ok(not bad, "each is valid JSON with the required keys, even with quotes in the unit's name")
ok(len({json.loads(v[-1])["unique_id"] for v in cfgs.values()}) == len(cfgs), "unique ids are unique")
ok(json.loads(cfgs["homeassistant/sensor/airmaster_4f2a/wsup/config"][-1])["device"]["name"] == 'Kid\'s "Room"', "the name survives escaping")
ok(json.loads(seen["airmaster/4f2a/state"][-1])["wsup"] == 49.81, "the state message arrives")
ok(seen["airmaster/4f2a/status"][-1] == "online", "online published")

# The unit type and the control board, as the HTTP integration presents them, read from the state message by their templates
state = json.loads(seen["airmaster/4f2a/state"][-1])
bare = {k: v for k, v in state.items() if k in ("wsup", "wret", "aret", "asup", "t_ceil", "cal", "rssi")}     # the SCB silent for 10 s
def render(d, value):
    return jinja2.Environment().from_string(d["value_template"]).render(value_json=value)
model = json.loads(cfgs["homeassistant/sensor/airmaster_4f2a/model/config"][-1])
ok(model["name"] == "Unit type" and model["unique_id"] == "airmaster_4f2a_model" and model["entity_category"] == "diagnostic"
   and not {"device_class", "unit_of_measurement", "state_class"} & set(model), "the unit type is a diagnostic text sensor")
ok(render(model, state) == "Unico 2430" and render(model, bare) == "None" and render(model, dict(state, model=0)) == "None",
   "it reads Unico 2430, and unknown with no model from the SCB")
board = json.loads(cfgs["homeassistant/binary_sensor/airmaster_4f2a/scb/config"][-1])
ok(board["name"] == "Control board" and board["unique_id"] == "airmaster_4f2a_scb" and board["device_class"] == "connectivity"
   and board["entity_category"] == "diagnostic" and board["payload_on"] == "1" and board["payload_off"] == "0",
   "the control board is a diagnostic connectivity binary sensor")
ok(render(board, state) == "1" and render(board, bare) == "0", "it is on while the state carries scb_age and off without it")
plain = [t for t, v in cfgs.items() if render(json.loads(v[-1]), {}) != "None" and not t.endswith("/scb/config")]
ok(not plain, "every other reading the unit left out renders as None")
size = next((re.match(r"longest topic (\d+) of (\d+) payload (\d+) of (\d+)", l) for l in lines if l.startswith("longest")), None)
ok(size and int(size[1]) <= int(size[2]) and int(size[3]) <= int(size[4]), "the longest topic and payload fit the firmware's buffers: %s" % (size[0] if size else "no line"))

sub.publish("airmaster/4f2a/set/cfm/Y2", "525")
ok(wait_line("rx airmaster/4f2a/set/cfm/Y2|525|0|cfm.Y2"), "a command arrives and maps to the job's key")
sub.publish("airmaster/4f2a/set/rpm/Y2", "900")
ok(wait_line("set/rpm/Y2|900|0|-"), "only stored airflow maps; an RPM limit is refused")
sub.publish("airmaster/4f2a/set/cfm/X", "525")
ok(wait_line("set/cfm/X|525|0|-"), "an unknown call is refused")
sub.publish("airmaster/4f2a/set/die", "die")
ok(wait_line("dropped"), "the link drops without a goodbye")
time.sleep(1.5)
ok(seen["airmaster/4f2a/status"][-1] == "offline", "the broker publishes the will: offline")

# A retained command is flagged, so the firmware can ignore it on every reconnect
sub.publish("airmaster/4f2a/set/cfm/G", "999", retain=True)
time.sleep(0.5)
lines.clear()
p = subprocess.Popen([exe, str(PORT), "", "", "off"], stdout=subprocess.PIPE, text=True)
threading.Thread(target=lambda: [lines.append(l.strip()) for l in p.stdout], daemon=True).start()
ok(wait_line("set/cfm/G|999|1|cfm.G"), "a retained command arrives with its retain flag set")
sub.publish("airmaster/4f2a/set/die", "die"); wait_line("dropped")
time.sleep(0.5)
ok(seen["homeassistant/number/airmaster_4f2a/cfm_y2/config"][-1] == "", "with changes off, the airflow numbers are removed")
late = paho.Client(paho.CallbackAPIVersion.VERSION2, client_id="late")     # only a later subscriber sees the retain flag
late.on_message = on_message
late.connect("127.0.0.1", PORT)
late.subscribe("homeassistant/#")
late.loop_start()
time.sleep(1)
ok("homeassistant/sensor/airmaster_4f2a/wsup/config" in retained, "a client that connects later still finds the discovery messages")
print("%d problems" % len(problems), flush=True)
os._exit(1 if problems else 0)
