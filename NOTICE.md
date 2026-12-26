# Work of others in this project

- **SigLIP 2** (Google), in the ONNX version of
  [onnx-community](https://huggingface.co/onnx-community/siglip2-base-patch16-224-ONNX),
  Apache License 2.0 (`licenses/Apache-2.0.txt`). `src/plant-words.bin` holds
  sentences turned into numbers with its text half by `tools/plant-words.py`.
  The picture half is not part of this repository; `bin/get-plant-model`
  fetches it.
- **[dalinicus/homeassistant-acinfinity](https://github.com/dalinicus/homeassistant-acinfinity)**,
  MIT License, Copyright (c) 2019 - 2023 Joakim Sørensen (@ludeeus): the
  requests and field names of the AC Infinity cloud in `src/acinfinity.cpp`.
- **[alexlenk/ecowitt_local](https://github.com/alexlenk/ecowitt_local)**, MIT
  License, Copyright (c) 2024 Alex Lenk: the field names of the Ecowitt
  gateway in `src/ecowitt.cpp`.
- **Omacut** and **Monologue**, MIT License, Copyright (c) David Heinemeier
  Hansson: watching the theme and the translations (`src/theme.cpp`,
  `src/translator.cpp`).

The MIT License is the one in `LICENSE`.

AC Infinity, Ecowitt, SANlight and Pulse Grow are names of their owners. This
project has nothing to do with them and is not endorsed by them. AC Infinity
offers no public interface; use this at your own risk.
