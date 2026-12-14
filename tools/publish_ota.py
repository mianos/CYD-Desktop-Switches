#!/usr/bin/env python3
"""Tell the panel to fetch a firmware URL and follow the progress.

Usage: publish_ota.py <url> [device]
`device` is the panel's sensor_name and defaults to bedroom — it picks the
cmnd/<device>/ota and stat/<device>/OTA topics, so the office panel is
`publish_ota.py <url> office`.
Exits 0 once the image is accepted, 1 if it is not, 2 on a broker failure.
"""
import sys
import time

import paho.mqtt.client as mqtt

DEVICE = sys.argv[2] if len(sys.argv) > 2 else "bedroom"
TOPIC_CMND = "cmnd/%s/ota" % DEVICE
TOPIC_STAT = "stat/%s/OTA" % DEVICE
# mqtt2.mianos.com is LAN-only; the address is the fallback when DNS is cold.
BROKERS = ["mqtt2.mianos.com", "131.84.1.112"]
DEADLINE_S = 240

url = sys.argv[1]
done = {"ok": False, "finished": False}


def new_client():
    try:
        return mqtt.Client(mqtt.CallbackAPIVersion.VERSION2)
    except AttributeError:  # paho < 2
        return mqtt.Client()


def on_connect(client, userdata, flags, rc, props=None):
    client.subscribe(TOPIC_STAT)
    client.publish(TOPIC_CMND, '{"url":"%s"}' % url)
    print("asked panel to pull", url, flush=True)


def on_message(client, userdata, msg):
    payload = msg.payload.decode()
    print("  ", payload, flush=True)
    if '"progress":100' in payload.replace(" ", ""):
        done["ok"] = True
        done["finished"] = True


def main():
    for host in BROKERS:
        client = new_client()
        client.on_connect = on_connect
        client.on_message = on_message
        try:
            client.connect(host, 1883, 30)
        except OSError as err:
            print("broker %s unreachable: %s" % (host, err), file=sys.stderr, flush=True)
            continue
        print("broker", host, flush=True)
        client.loop_start()
        start = time.time()
        while time.time() - start < DEADLINE_S and not done["finished"]:
            time.sleep(1)
        client.loop_stop()
        client.disconnect()
        # The panel reboots the moment it reports 100, so a broker drop after
        # that is success, not failure.
        return 0 if done["ok"] else 1
    return 2


if __name__ == "__main__":
    sys.exit(main())
