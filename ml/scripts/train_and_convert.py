"""
1) Train YOLOv8n-cls on dataset/
2) Export to ONNX
3) Quantize to int8 .espdl for ESP32-S3 (ESP-PPQ)
Run:  python ml/scripts/train_and_convert.py        (Python 3.10-3.12)
Needs: pip install ultralytics esp-ppq onnx onnxruntime onnxslim
"""
import os
from pathlib import Path

os.chdir(Path(__file__).resolve().parents[1])  # run from ml/ wherever it is called

import glob, shutil
import numpy as np
import torch
from PIL import Image
from ultralytics import YOLO

IMGSZ = 96                           # small input -> fast on ESP32
CLASSES = ["fire", "flood", "normal", "rain"]   # alphabetical = YOLO class order

# ---------- 1. TRAIN ----------
model = YOLO("yolov8n-cls.pt")       # smallest YOLO classifier (pretrained)
model.train(data="dataset", epochs=30, imgsz=IMGSZ, batch=16, device="cpu",
            name="farm", exist_ok=True)
best = YOLO(str(model.trainer.best))     # path to best.pt

# ---------- 2. EXPORT ONNX ----------
onnx_path = best.export(format="onnx", imgsz=IMGSZ, opset=13, simplify=True, dynamic=False)
shutil.copy(onnx_path, "models/farm_cls.onnx")

# ---------- 3. QUANTIZE -> .espdl ----------
from esp_ppq.api import espdl_quantize_onnx

def load(path):
    # YOLO cls preprocessing: RGB, resize, /255 (mean 0, std 1)
    im = Image.open(path).convert("RGB").resize((IMGSZ, IMGSZ))
    return torch.from_numpy(np.asarray(im, np.float32) / 255.0).permute(2, 0, 1)

calib = [load(p) for p in sorted(glob.glob("dataset/train/*/*.jpg"))]
calib_loader = torch.utils.data.DataLoader(calib, batch_size=8, shuffle=False)

espdl_quantize_onnx(
    onnx_import_file="models/farm_cls.onnx",
    espdl_export_file="models/farm_cls.espdl",
    calib_dataloader=calib_loader,
    calib_steps=len(calib_loader),
    input_shape=[1, 3, IMGSZ, IMGSZ],
    target="esp32s3",
    num_of_bits=8,
    collate_fn=lambda b: b.to("cpu"),
    device="cpu",
    error_report=True,
    export_test_values=True,     # lets model->test() verify the model on the chip
    verbose=1,
)
print("Model ready: models/farm_cls.espdl")
