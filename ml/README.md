# ML — Farm-State Classifier

YOLOv8n-cls model that labels a top-view farmland image as **fire**, **flood**,
**normal** or **rain**, quantized to int8 for the ESP32-S3 with ESP-DL. The
main firmware embeds `models/farm_cls.espdl` directly (see
[`firmware/main/ai_farm_cls.cpp`](../firmware/main/ai_farm_cls.cpp)).

## Layout

| Path | Contents |
|---|---|
| `dataset/` | 200 images: `train/` (40 per class) and `val/` (10 per class) |
| `models/farm_cls.onnx` | Trained model, float (PC inference, tests) |
| `models/farm_cls.espdl` | Int8 ESP-DL model, 1.5 MB, **used by the firmware** |
| `scripts/make_dataset.py` | Generates the synthetic dataset |
| `scripts/train_and_convert.py` | Train → export ONNX → quantize to `.espdl` |
| `scripts/test_model.py` | Classify any image on the PC with the ONNX model |
| `esp32-demo/` | Minimal standalone ESP-IDF project that only runs the classifier |
| `esp32-demo/prebuilt/` | Ready-to-flash binaries of that demo |

## Retrain

```sh
pip install ultralytics esp-ppq onnx onnxruntime onnxslim   # Python 3.10–3.12
python ml/scripts/train_and_convert.py
```

Scripts can be run from any directory; outputs go to `ml/models/`. Rebuild the
firmware afterwards — it picks up the new `farm_cls.espdl` automatically. Keep
the class order `fire, flood, normal, rain` (the firmware and tests check it).

## Try it on the PC

```sh
pip install onnxruntime numpy pillow
python ml/scripts/test_model.py ml/dataset/val/rain/rain_003.jpg
```

## Standalone demo (optional)

Flash the prebuilt demo — it classifies four embedded images every 3 s and
drives GPIO 2 on fire/flood:

```sh
cd ml/esp32-demo/prebuilt
python -m esptool --chip esp32s3 -b 460800 write_flash --flash_mode dio --flash_size 16MB \
  0x0 bootloader.bin 0x8000 partition-table.bin 0x10000 esp32_farm_cls.bin
```

Or build it: `cd ml/esp32-demo && idf.py set-target esp32s3 build flash monitor`.
The demo keeps its own copy of the model in `esp32-demo/main/model/`.

## Pipeline

1. **Train** — YOLOv8n-cls (Ultralytics), 96×96 input, 30 epochs.
2. **Export** — PyTorch → ONNX (opset 13).
3. **Quantize** — ESP-PPQ → int8 `.espdl`, calibrated on the training set.
4. **Run** — ESP-DL decodes the JPEG, resizes to 96×96 and classifies (~45 ms on the ESP32-S3).

Results: 100 % validation accuracy (float), 199/200 images correct after int8
quantization. To train a custom **YOLO11n detector** on real photos instead,
see [docs/train-custom-yolo11n.md](../docs/train-custom-yolo11n.md).
