# ESPHome External Components

A collection of custom [external components](https://esphome.io/components/external_components.html) for ESPHome.

## Components

| Component | Platform | Description |
|-----------|----------|-------------|
| [`example_sensor`](components/example_sensor) | `sensor` | Template component that publishes a counter value. Use it as a starting point for new components. |

## Usage

Add the repository to your device configuration:

```yaml
external_components:
  - source: github://SomeBlackMagic/ESPHome-External-Components@master
    components: [example_sensor]

sensor:
  - platform: example_sensor
    name: "Example Sensor"
    multiplier: 2.5
    update_interval: 10s
```

## Repository layout

```
components/
  <component_name>/
    __init__.py          # component root: namespace, CODEOWNERS, DEPENDENCIES
    sensor.py            # platform config schema + code generation (one file per platform)
    <component_name>.h   # C++ class declaration
    <component_name>.cpp # C++ implementation
examples/
  <component_name>.yaml  # example config, also compiled by CI
.github/workflows/ci.yml # validates and compiles every example
```

## Adding a new component

1. Copy `components/example_sensor` to `components/<new_name>` and rename the namespace, classes and files.
2. Add an example config to `examples/<new_name>.yaml` that uses a local source (`path: ../components`).
3. Add the example to the `matrix.file` list in `.github/workflows/ci.yml`.
4. Add a row to the components table above.

## Local development

```bash
pip install esphome
esphome config examples/example_sensor.yaml
esphome compile examples/example_sensor.yaml
```
