"""
Give an image -> the model says what it is: fire, flood, normal or rain.

Usage:
  python test_model.py photo.jpg     # classify this image
  python test_model.py               # asks you for image paths (type q to quit)

Needs: pip install onnxruntime numpy pillow
"""
import sys
from pathlib import Path

import numpy as np
import onnxruntime as ort
from PIL import Image

MODEL = Path(__file__).resolve().parents[1] / "models" / "farm_cls.onnx"
CLASSES = ["fire", "flood", "normal", "rain"]   # same order as training
IMGSZ = 96

session = ort.InferenceSession(str(MODEL))
input_name = session.get_inputs()[0].name


def classify(path):
    # same preprocessing as training: RGB, resize 96x96, /255
    im = Image.open(path).convert("RGB").resize((IMGSZ, IMGSZ))
    x = (np.asarray(im, np.float32) / 255.0).transpose(2, 0, 1)[None]
    probs = session.run(None, {input_name: x})[0][0]

    best = int(np.argmax(probs))
    print(f"\nImage: {path}")
    print(f"Result: {CLASSES[best].upper()}  ({probs[best]:.1%})")
    for name, p in zip(CLASSES, probs):
        print(f"  {name:7s} {p:6.1%}")
    if CLASSES[best] in ("fire", "flood"):
        print("  !!! ALERT !!!")


if len(sys.argv) > 1:
    classify(sys.argv[1])
else:
    while True:
        path = input("\nImage path (q to quit): ").strip().strip('"')
        if path.lower() == "q":
            break
        if not Path(path).is_file():
            print("File not found.")
            continue
        classify(path)
