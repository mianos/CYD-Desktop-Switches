#!/usr/bin/env python3
"""Publish a file to a topic.  Usage: pub.py <topic> <file>"""
import sys

import paho.mqtt.client as mqtt

topic, path = sys.argv[1], sys.argv[2]
payload = open(path, "rb").read()
c = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2)
c.connect("mqtt2.mianos.com", 1883, 30)
c.loop_start()
info = c.publish(topic, payload, qos=1)
info.wait_for_publish(5)
c.loop_stop()
c.disconnect()
print("published %d bytes to %s" % (len(payload), topic))
