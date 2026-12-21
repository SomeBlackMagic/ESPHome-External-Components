"""Example external component for ESPHome.

This package is the component root. Platform-specific config
(e.g. ``sensor:``) lives in ``sensor.py`` next to this file.
"""

import esphome.codegen as cg

CODEOWNERS = ["@SomeBlackMagic"]

example_sensor_ns = cg.esphome_ns.namespace("example_sensor")
