#!/usr/bin/env python3
"""Makes src/plant-words.bin: the sentences a photo is held against, worked out
once with the text half of SigLIP 2 (see src/planteye.h).

    uv run --with onnxruntime --with 'tokenizers<1' --with numpy \
        tools/plant-words.py text_model_quantized.onnx tokenizer.json src/plant-words.bin

Both files come from onnx-community/siglip2-base-patch16-224-ONNX on Hugging
Face. Run it without a network: the onnxruntime from PyPI reports its use to
Microsoft (seen with 1.29; the one Arch builds, which the app uses, cannot).
"""
import struct
import sys

import numpy as np
import onnxruntime
from tokenizers import Tokenizer

PLANTS = ["a photo of a cannabis plant", "a photo of cannabis plants in a grow tent",
          "a photo of marijuana plants under LED grow lights", "a close-up photo of a cannabis bud",
          "a photo of a cannabis leaf", "a photo of a small cannabis seedling in a pot"]
OTHERS = ["a photo of a person", "a photo of a group of people", "a selfie", "a photo of an animal", "a photo of a meal",
          "a photo of a room", "a photo of a kitchen", "a photo of a street", "a photo of a car", "a photo of a building",
          "a photo of a landscape", "a photo of a document", "a photo of a receipt", "a screenshot", "a photo of a computer",
          "a photo of a product in a shop", "a photo of a tool", "a photo of an electrical device", "a photo of furniture",
          "a photo of clothes", "a photo of a houseplant", "a photo of a tomato plant", "a photo of a garden",
          "a photo of trees", "a photo of flowers", "a photo of vegetables", "a photo of herbs in a pot",
          "a photo of an object on a table", "a photo of the sky", "a blurry dark photo"]
LENGTH = 64   # the model was taught with sentences filled up to this

model, tokens, out = sys.argv[1:]
tokenizer = Tokenizer.from_file(tokens)
session = onnxruntime.InferenceSession(model)
ids = [(tokenizer.encode(s).ids + [0] * LENGTH)[:LENGTH] for s in PLANTS + OTHERS]
words = session.run(["pooler_output"], {"input_ids": np.array(ids, dtype=np.int64)})[0]
words /= np.linalg.norm(words, axis=1, keepdims=True)
with open(out, "wb") as f:
    f.write(struct.pack("<2i", len(PLANTS), len(OTHERS)) + words.astype("<f4").tobytes())
